"""Uji push sensor api KY-026 tanpa hardware/jaringan: poster injeksi mencatat
push, bridge membaca baris `FLAME`. Jalankan: python test_flame_bridge.py"""

import os
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

os.environ["NEXT_API_URL"] = "http://127.0.0.1:3999"
os.environ["FIRE_DEVICE_ID"] = "FP-01"

from fingerprint_serial import FingerprintBridge  # noqa: E402


class Poster:
    """Mencatat push; `fail_first` membuat N panggilan awal gagal."""

    def __init__(self, fail_first=0):
        self.calls = []
        self.fail_first = fail_first
        self.lock = threading.Lock()

    def __call__(self, url, payload):
        with self.lock:
            self.calls.append((url, dict(payload)))
            n = len(self.calls)
            if n <= self.fail_first:
                raise ConnectionError("down")
        return None


class BlockingPoster(Poster):
    """Panggilan ke-`block_at` menunggu sampai `release()` dipanggil."""

    def __init__(self, block_at):
        super().__init__()
        self.block_at = block_at
        self.started = threading.Event()
        self.gate = threading.Event()

    def __call__(self, url, payload):
        with self.lock:
            self.calls.append((url, dict(payload)))
            n = len(self.calls)
        if n == self.block_at:
            self.started.set()
            self.gate.wait(5.0)
        return None

    def release(self):
        self.gate.set()


class DownPoster(Poster):
    """Server mati: semua push gagal sampai `up` di-set."""

    def __init__(self):
        super().__init__()
        self.up = False

    def __call__(self, url, payload):
        with self.lock:
            self.calls.append((url, dict(payload)))
            if not self.up:
                raise ConnectionError("down")
        return None


def wait_for(pred, timeout=5.0):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if pred():
            return True
        time.sleep(0.02)
    return False


def check(name, cond):
    print(("OK  " if cond else "FAIL") + name)
    if not cond:
        raise SystemExit(f"GAGAL: {name}")


def make(poster):
    b = FingerprintBridge(port="FAKE", opener=lambda p, x: None, poster=poster)
    b._flame_retry_delay = 0.05
    return b


def states(p):
    return [c[1]["is_flame"] for c in p.calls]


# 1. Normal + transisi awal selalu push
p = Poster()
b = make(p)
b._handle("FLAME 1 1234")
check("state normal", b.flame["api"] is True and b.flame["adc"] == 1234)
check("status() flame", b.status()["flame"]["adc"] == 1234)
check(
    "push awal terkirim",
    wait_for(lambda: len(p.calls) == 1) and p.calls[0][1]["is_flame"] is True,
)
check("url benar", p.calls[0][0] == "http://127.0.0.1:3999/api/fire/events")
check("device ikut", p.calls[0][1]["device_id"] == "FP-01")

# 2. Korup diabaikan, state tetap
b._handle("FLAME xyz")
b._handle("FLAME")
b._handle("FLAME 2 100")
check("korup tidak sentuh state", b.flame["api"] is True and b.flame["adc"] == 1234)
check("korup tidak push", len(p.calls) == 1)

# 3. ADC invalid -> None tapi push jalan; 1->0 push
b._handle("FLAME 0 99999")
check("adc invalid jadi None", b.flame["adc"] is None)
check("1->0 push", wait_for(lambda: len(p.calls) == 2) and p.calls[1][1]["is_flame"] is False)

# 4. Heartbeat sama state di-throttle
b.fire_heartbeat_interval = 30.0
b._last_flame_push_at = time.time()
b._handle("FLAME 0 0")
time.sleep(0.2)
check("heartbeat di-throttle", len(p.calls) == 2)
b._last_flame_push_at = time.time() - 31.0
b._handle("FLAME 0 0")
check("heartbeat >30s push", wait_for(lambda: len(p.calls) == 3))

# 5. Gagal lalu pulih: transisi terbaru menang, payload usang tidak diulang
p2 = Poster(fail_first=1)
b2 = make(p2)
b2._handle("FLAME 1 500")
b2._handle("FLAME 0 10")
check("transisi terbaru terkirim", wait_for(lambda: len(p2.calls) == 2, 8.0))
check("gagal lalu sukses", states(p2) == [True, False])
check(
    "state sukses tercatat",
    wait_for(lambda: b2.flame_last_push_ok is True, 8.0)
    and b2._last_flame_pushed_state is False,
)

# 6. Steady-state 0 -> 1 -> 0 saat `1` masih in-flight (bug throttle lama)
p3 = BlockingPoster(block_at=2)
b3 = make(p3)
b3._handle("FLAME 0 10")
check(
    "steady awal 0 sukses",
    wait_for(lambda: len(p3.calls) == 1 and b3._last_flame_pushed_state is False),
)
b3._handle("FLAME 1 500")
check("push 1 sedang in-flight", p3.started.wait(5.0) and b3._flame_inflight is not None)
# Baru saja sukses `0`: throttle 30 dtk akan membuang `0` berikutnya bila state
# dibandingkan ke `_last_flame_pushed_state` saja, bukan ke payload in-flight.
b3._last_flame_push_at = time.time()
b3._handle("FLAME 0 20")
check("0 saat 1 in-flight tidak dibuang", len(b3._flame_pending) == 1)
p3.release()
check("transisi 0 terakhir terkirim", wait_for(lambda: len(p3.calls) == 3, 8.0))
check("urutan 0-1-0", states(p3) == [False, True, False])
check("state akhir False", wait_for(lambda: b3._last_flame_pushed_state is False, 2.0))

# 7. Server down: heartbeat tidak membanjiri antrean, transisi terbaru menang
p4 = DownPoster()
b4 = make(p4)
b4._handle("FLAME 1 500")
check("gagal tercatat", wait_for(lambda: b4.flame_last_push_ok is False))
for _ in range(20):
    b4._handle("FLAME 1 500")  # heartbeat sama state: harus di-skip
check("antrean tidak banjir heartbeat", len(b4._flame_pending) <= 1)
b4._handle("FLAME 0 20")
check("transisi 0 masuk antrean", len(b4._flame_pending) <= 2)
p4.up = True
check("transisi terbaru akhirnya terkirim", wait_for(lambda: b4._last_flame_pushed_state is False, 10.0))
check("tidak ada False terbuang", states(p4)[-1] is False)
check("antrean kosong setelah pulih", wait_for(lambda: not b4._flame_pending, 5.0))
b4.stop()

# 8. stop() menghentikan worker yang sedang menunggu retry, cepat
p5 = DownPoster()
b5 = make(p5)
b5._flame_retry_delay = 5.0
b5._handle("FLAME 1 77")
check("worker retry menunggu", wait_for(lambda: b5.flame_last_push_ok is False))
t0 = time.time()
b5.stop()
elapsed = time.time() - t0
check("stop cepat", elapsed < 1.0)
check("worker mati", b5._flame_worker is not None and not b5._flame_worker.is_alive())

# 9. NEXT_API_URL="" mematikan push
os.environ["NEXT_API_URL"] = ""
b6 = make(Poster())
b6._handle("FLAME 1 42")
check("push dimatikan", b6.flame["api"] is True and b6.flame_last_push_ok is None)
os.environ["NEXT_API_URL"] = "http://127.0.0.1:3999"

print("\nSMOKE_FLAME_OK")
