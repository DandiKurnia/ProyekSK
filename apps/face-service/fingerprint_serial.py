"""Jembatan USB Serial ke firmware ESP32 gabungan (R503 + RC522 RFID, satu board).

Peran modul ini:
1. Buka COM port, baca baris event dari firmware, kirim perintah.
2. Jalankan perintah sinkron (PING/ENROLL/DELETE/CLEAR/LED_OK/CARD) dengan timeout.
3. Simpan **sesi verifikasi** lokal: firmware memindai 1:N terus-menerus tanpa
   perintah `VERIFY`, jadi yang menentukan "MATCH/CARD ini milik siapa" adalah
   sesi di sini.

Aturan sesi (lihat ObsidianAllProgramSK/docs/fingerprint.md):
- Sesi dibuka saat wajah terkunci: `open_session(student_id, slot, uids, ttl)`.
  `slot` = slot jari yang ditunggu (boleh None), `uids` = kartu terikat siswa.
- Hanya event `MATCH <slot> <conf>` / `CARD <uid>` **setelah** sesi dibuka yang
  dihitung; event di luar sesi dibuang.
- Salah satu faktor cocok -> `verified` (`method` = fingerprint|rfid). Faktor
  salah -> percobaan bertambah; habis `MAX_ATTEMPTS` -> `failed`. Lewat TTL -> `expired`.
- Jendela daftar kartu terpisah: `open_card()` -> `CARD_OK <uid>` / `CARD_TIMEOUT`.

Threading: satu thread pembaca baris; semua state dikunci `_lock`.
"""

from __future__ import annotations

import json
import os
import threading
import time
import urllib.request
from collections import deque
from typing import Callable, Optional

import serial  # pyserial
from serial.tools import list_ports

BAUD = 115200  # USB Serial ke laptop (UART2 ke sensor tetap 57600)
ENROLL_TIMEOUT = 40.0  # 2 sampel x 15 dtk tunggu jari + cadangan
MAX_ATTEMPTS = 3  # Jumlah salah tempel sebelum sesi 2FA hangus
DEFAULT_TTL = 30.0  # Umur sesi 2FA (detik)

# Prefiks USB-Serial yang umum di ESP32 DevKit
_PORT_HINTS = ("CH340", "CP210", "USB-SERIAL", "USB SERIAL", "FT232", "ESP32")


def find_port() -> Optional[str]:
    """Tebak COM port ESP32: env `FP_SERIAL_PORT` > nama USB-Serial > port pertama."""
    env = os.environ.get("FP_SERIAL_PORT")
    if env:
        return env
    ports = list(list_ports.comports())
    for p in ports:
        text = f"{p.description} {p.manufacturer}".upper()
        if any(h in text for h in _PORT_HINTS):
            return p.device
    return ports[0].device if ports else None


class FingerprintBridge:
    """Satu instance per proses: port serial hanya boleh dibuka satu kali."""

    def __init__(
        self,
        port: Optional[str] = None,
        baud: int = BAUD,
        opener: Optional[Callable[[str, int], "serial.SerialBase"]] = None,
        poster: Optional[Callable[[str, dict], None]] = None,
    ):
        self.port = port
        self.baud = baud
        # `opener` bisa diganti di test (firmware palsu) tanpa menyentuh hardware
        self._opener = opener or (lambda p, b: serial.Serial(p, b, timeout=0.2))
        # `poster` bisa diganti di test agar push HTTP tidak menyentuh jaringan
        self._poster = poster or _post_json
        self._ser = None
        self._lock = threading.RLock()
        self._new = threading.Condition(self._lock)
        self._events: list[tuple[str, list[str]]] = []  # Riwayat event terurai
        self._running = False
        self._thread: Optional[threading.Thread] = None
        self.connected = False
        self.sensor_ok: Optional[bool] = None  # None = belum ada kabar BOOT/READY
        self.firmware = ""
        self.template_count = 0
        self.last_event = ""  # Baris terakhir mentah (untuk /fingerprint/status)
        self.ignored_matches = 0  # MATCH/CARD datang tanpa sesi aktif
        self.last_card = ""  # UID kartu terakhir (untuk /rfid/status)
        self.last_rfid = ""  # Nama reader dari baris READY ("" = belum dilaporkan)
        self._enroll: Optional[dict] = None  # Progres ENROLL jari untuk polling UI
        self._card: Optional[dict] = None  # Jendela daftar kartu untuk polling UI
        self._session: dict = {"state": "idle"}
        # Sensor api KY-026: status terakhir + hasil push ke Next.js
        self.flame: Optional[dict] = None
        self.flame_last_push_ok: Optional[bool] = None
        self.flame_last_push_error: Optional[str] = None
        self.api_url = os.environ.get("NEXT_API_URL", "http://127.0.0.1:3000").strip()
        self.fire_device_id = os.environ.get("FIRE_DEVICE_ID", "").strip() or None
        self.fire_heartbeat_interval = _float_env("FIRE_HEARTBEAT_PUSH_INTERVAL", 30.0)
        self._last_flame_push_at = 0.0
        self._last_flame_pushed_state: Optional[bool] = None
        self._flame_pending: deque[dict] = deque(maxlen=16)
        self._flame_inflight: Optional[dict] = None
        self._flame_cv = threading.Condition(self._lock)
        self._flame_worker: Optional[threading.Thread] = None
        self._flame_stop = False
        self._flame_retry_delay = 2.0

    # ---------- Koneksi ----------
    def start(self) -> None:
        """Buka port + mulai thread pembaca. Aman dipanggil berulang."""
        with self._lock:
            if self._running:
                return
            self._running = True
            self._flame_stop = False
        self._thread = threading.Thread(target=self._run, name="fp-serial", daemon=True)
        self._thread.start()

    def stop(self) -> None:
        with self._lock:
            self._running = False
            ser, self._ser = self._ser, None
            self.connected = False
            self._new.notify_all()
            self._flame_stop = True
            self._flame_cv.notify_all()
            worker = self._flame_worker
        if ser is not None:
            try:
                ser.close()
            except Exception:
                pass
        # Worker daemon: join singkat bila sedang menunggu antrean/retry.
        if worker is not None and worker.is_alive():
            worker.join(timeout=1.0)

    def _run(self) -> None:
        """Loop koneksi: buka port, baca baris; kabel lepas -> coba lagi tiap 2 dtk."""
        while self._running:
            if self._ser is None:
                port = self.port or find_port()
                if not port:
                    time.sleep(2.0)
                    continue
                try:
                    ser = self._opener(port, self.baud)
                except Exception:
                    time.sleep(2.0)  # Port dipakai proses lain / belum tercolok
                    continue
                with self._lock:
                    self.port, self._ser, self.connected = port, ser, True
                    self._new.notify_all()
            try:
                raw = self._ser.readline()  # timeout 0.2 dtk -> tidak memblok loop
            except Exception:
                with self._lock:
                    self.connected = False
                    try:
                        self._ser.close()
                    except Exception:
                        pass
                    self._ser = None
                time.sleep(2.0)
                continue
            line = raw.decode("utf-8", "ignore").strip()
            if line:
                self._handle(line)

    # ---------- Parsing ----------
    def _handle(self, line: str) -> None:
        parts = line.split()
        verb, args = parts[0], parts[1:]
        with self._lock:
            self.last_event = line
            self._events.append((verb, args))
            if len(self._events) > 500:
                del self._events[:250]  # Batasi memori; penunggu memakai indeks

            if verb == "BOOT":
                self.firmware = " ".join(args)
                self.sensor_ok = None
            elif verb == "READY":
                self.sensor_ok = True
                self.template_count = _int(args, 0, self.template_count)
                self.last_rfid = " ".join(args[1:])  # "READY <n> RFID" -> nama reader
            elif verb == "SENSOR_FAIL":
                self.sensor_ok = False
            elif verb == "PONG":
                self.template_count = _int(args, 0, self.template_count)
            elif verb in ("ENROLL_OK", "DELETE_OK", "CLEAR_OK"):
                self.template_count = None  # Tidak akurat lagi; di-refresh via PING
                if verb == "ENROLL_OK" and self._enroll:
                    self._enroll.update(stage="done", ok=True)
            elif verb in ("ENROLL_FAIL", "DELETE_FAIL", "CLEAR_FAIL"):
                if verb == "ENROLL_FAIL" and self._enroll:
                    self._enroll.update(stage="done", ok=False, code=_int(args, 1, -1))
            elif verb == "ENROLLING":
                self._enroll = {
                    "slot": _int(args, 0, 0),
                    "stage": "wait_finger_1",
                    "ok": None,
                    "code": None,
                    "started_at": time.time(),
                }
            elif verb == "PLACE" and self._enroll:
                # PLACE dikirim 2x: sampel pertama & kedua
                self._enroll["stage"] = (
                    "wait_finger_2" if self._enroll["stage"] != "wait_finger_1" else "wait_finger_1"
                )
            elif verb == "REMOVE" and self._enroll:
                self._enroll["stage"] = "wait_finger_2"
            elif verb == "CARDWAIT" and self._card:
                self._card["stage"] = "waiting"  # Jendela enroll kartu dibuka firmware
            elif verb in ("CARD", "CARD_OK"):
                uid = (args[0] if args else "").upper()
                if uid:
                    self.last_card = uid
                    self._apply_card(uid)
                    if self._card and self._card.get("stage") in ("sending", "waiting"):
                        self._card.update(stage="done", ok=True, uid=uid)
            elif verb == "CARD_TIMEOUT" and self._card:
                self._card.update(stage="done", ok=False)
            elif verb in ("MATCH", "NOMATCH"):
                self._apply_match(verb, args)
            elif verb == "FLAME":
                self._handle_flame(args)

            self._new.notify_all()  # Bangunkan penunggu perintah/sesi

    # ---------- Sensor api KY-026 ----------
    def _handle_flame(self, args: list[str]) -> None:
        """Terapkan `FLAME <0|1> [adc]`; push ke Next.js lewat worker (non-blok)."""
        if not args or args[0] not in ("0", "1"):
            return  # Baris rusak: jangan sentuh state sebelumnya
        is_flame = args[0] == "1"
        adc: Optional[int] = None
        if len(args) >= 2:
            try:
                val = int(args[1])
            except ValueError:
                val = -1
            if 0 <= val <= 4095:
                adc = val

        now = time.time()
        self.flame = {"api": is_flame, "adc": adc, "at": now}
        if not self.api_url:
            return  # Push HTTP dimatikan lewat NEXT_API_URL=""

        effective_last_state: Optional[bool]
        if self._flame_pending:
            effective_last_state = bool(self._flame_pending[-1]["is_flame"])
        elif self._flame_inflight is not None:
            effective_last_state = bool(self._flame_inflight["is_flame"])
        else:
            effective_last_state = self._last_flame_pushed_state
        state_changed = (
            effective_last_state is None or effective_last_state != is_flame
        )

        if not state_changed:
            # Server down / antrean sibuk: jangan banjiri deque dengan heartbeat.
            if self._flame_pending or self._flame_inflight is not None:
                return
            # Heartbeat hanya untuk menjaga devices.last_seen_at tetap segar.
            if now - self._last_flame_push_at < self.fire_heartbeat_interval:
                return

        payload: dict = {
            "is_flame": is_flame,
            "adc_value": adc,
            "read_at": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(now)),
        }
        if self.fire_device_id:
            payload["device_id"] = self.fire_device_id
        if self.firmware:
            payload["firmware_version"] = self.firmware
        self._enqueue_flame_push(payload)

    def _enqueue_flame_push(self, payload: dict) -> None:
        """Masukkan ke antrean kecil; transisi terbaru menang. Di dalam `_lock`."""
        if len(self._flame_pending) == self._flame_pending.maxlen:
            self._flame_pending.popleft()  # Batasi memori; jangan buang elemen terkanan
        self._flame_pending.append(payload)
        if self._flame_worker is None or not self._flame_worker.is_alive():
            self._flame_worker = threading.Thread(
                target=self._flame_push_loop, name="flame-push", daemon=True
            )
            self._flame_worker.start()
        self._flame_cv.notify()

    def _flame_push_loop(self) -> None:
        """Satu worker: kirim berurutan, retry payload gagal tanpa membuang transisi baru."""
        url = self.api_url.rstrip("/") + "/api/fire/events"
        while True:
            with self._flame_cv:
                while not self._flame_pending and not self._flame_stop:
                    self._flame_cv.wait(1.0)
                if self._flame_stop:
                    self._flame_inflight = None
                    return
                payload = self._flame_pending.popleft()
                self._flame_inflight = payload
            try:
                self._poster(url, payload)
            except Exception as exc:
                with self._flame_cv:
                    self.flame_last_push_ok = False
                    self.flame_last_push_error = str(exc)
                    self._flame_inflight = None
                    # Antrean kosong -> retry payload ini. Ada payload lebih baru ->
                    # payload yang gagal sudah usang; transisi terbaru menang.
                    if not self._flame_pending and not self._flame_stop:
                        self._flame_pending.appendleft(payload)
                        self._flame_cv.wait(self._flame_retry_delay)
                if self._flame_stop:
                    return
                continue
            with self._flame_cv:
                self._flame_inflight = None
                self.flame_last_push_ok = True
                self.flame_last_push_error = None
                self._last_flame_push_at = time.time()
                self._last_flame_pushed_state = bool(payload["is_flame"])

    def _apply_match(self, verb: str, args: list[str]) -> None:
        """Terapkan event sidik jari ke sesi. Dipanggil sudah di dalam `_lock`."""
        s = self._session
        if not self._session_active(s):
            self.ignored_matches += 1  # Jari di luar sesi: bukan absensi
            return

        if verb == "NOMATCH":
            self._fail_attempt(s, "no_match")
            return

        slot = _int(args, 0, -1)
        score = _int(args, 1, 0)
        if s.get("slot") is not None and slot == s["slot"]:
            s.update(
                state="verified",
                method="fingerprint",
                matched_slot=slot,
                score=score,
                reason="ok",
                verified_at=time.time(),  # dipakai Route Handler untuk batas umur bukti
            )
            return

        # Wajah siswa A tetapi jari slot lain (milik siswa B)
        s.update(matched_slot=slot, score=score)
        self._fail_attempt(s, "slot_mismatch")

    def _apply_card(self, uid: str) -> None:
        """Terapkan tap kartu ke sesi. Dipanggil sudah di dalam `_lock`."""
        s = self._session
        if not self._session_active(s):
            self.ignored_matches += 1  # Tap di luar sesi: bukan absensi
            return
        if uid in (s.get("uids") or ()):
            s.update(
                state="verified",
                method="rfid",
                matched_uid=uid,
                reason="ok",
                verified_at=time.time(),
            )
            return
        s["matched_uid"] = uid
        self._fail_attempt(s, "uid_mismatch")

    def _session_active(self, s: dict) -> bool:
        if s.get("state") == "waiting" and time.time() < s.get("deadline", 0):
            return True
        if s.get("state") == "waiting":
            self._session = {**s, "state": "expired", "reason": "timeout"}
        return False

    def _fail_attempt(self, s: dict, reason: str) -> None:
        """Satu percobaan salah; habis `MAX_ATTEMPTS` -> sesi gagal. Di dalam `_lock`."""
        s["attempts"] = s.get("attempts", 0) + 1
        s["reason"] = reason
        if s["attempts"] >= MAX_ATTEMPTS:
            s["state"] = "failed"

    # ---------- Utilitas ----------
    def _wait(self, verbs: tuple[str, ...], timeout: float) -> Optional[tuple[str, list[str]]]:
        """Tunggu event dengan salah satu `verb` baru (bukan riwayat lama)."""
        deadline = time.time() + timeout
        with self._lock:
            start = len(self._events)  # Abaikan event sebelum perintah dikirim
            while True:
                for verb, args in self._events[start:]:
                    if verb in verbs:
                        return verb, args
                sisa = deadline - time.time()
                if sisa <= 0 or not self._running:
                    return None
                self._new.wait(min(sisa, 0.2))

    def _send(self, cmd: str) -> bool:
        with self._lock:
            ser = self._ser
        if ser is None:
            return False
        try:
            ser.write((cmd + "\n").encode())
            ser.flush()
            return True
        except Exception:
            return False

    # ---------- Perintah sinkron ----------
    def ping(self, timeout: float = 2.0) -> dict:
        if not self._send("PING"):
            return {"ok": False, "error": "serial tidak terhubung"}
        hit = self._wait(("PONG",), timeout)
        if not hit:
            return {"ok": False, "error": "timeout menunggu PONG"}
        count = _int(hit[1], 0, self.template_count)
        with self._lock:
            self.template_count = count
        return {"ok": True, "template_count": count}

    def enroll(self, slot: int) -> dict:
        """Blokir sampai ENROLL_OK / ENROLL_FAIL (maks ENROLL_TIMEOUT)."""
        if not 1 <= slot <= 200:
            return {"ok": False, "error": "slot harus 1..200"}
        with self._lock:
            self._enroll = {"slot": slot, "stage": "sending", "ok": None, "code": None,
                            "started_at": time.time()}
        if not self._send(f"ENROLL {slot}"):
            with self._lock:
                self._enroll = None
            return {"ok": False, "error": "serial tidak terhubung"}

        hit = self._wait(("ENROLL_OK", "ENROLL_FAIL", "ERR_UNKNOWN"), ENROLL_TIMEOUT)
        if not hit:
            with self._lock:
                self._enroll = None
            return {"ok": False, "error": "timeout enrollment (jari tidak ditempel?)"}
        verb, args = hit
        if verb == "ENROLL_OK":
            return {"ok": True, "slot": _int(args, 0, slot), "code": 0}
        return {
            "ok": False,
            "slot": slot,
            "code": _int(args, 1, -1),
            "error": f"enrollment gagal (kode {_int(args, 1, -1)})",
        }

    def delete(self, slot: int, timeout: float = 3.0) -> dict:
        if not self._send(f"DELETE {slot}"):
            return {"ok": False, "error": "serial tidak terhubung"}
        hit = self._wait(("DELETE_OK", "DELETE_FAIL", "ERR_UNKNOWN"), timeout)
        if not hit or hit[0] != "DELETE_OK":
            return {"ok": False, "slot": slot, "error": "hapus slot gagal"}
        return {"ok": True, "slot": slot}

    def clear(self, timeout: float = 5.0) -> dict:
        if not self._send("CLEAR"):
            return {"ok": False, "error": "serial tidak terhubung"}
        hit = self._wait(("CLEAR_OK", "CLEAR_FAIL", "ERR_UNKNOWN"), timeout)
        return {"ok": bool(hit) and hit[0] == "CLEAR_OK", "error": None if hit and hit[0] == "CLEAR_OK" else "clear gagal"}

    def led_ok(self, timeout: float = 2.0) -> dict:
        if not self._send("LED_OK"):
            return {"ok": False, "error": "serial tidak terhubung"}
        hit = self._wait(("LED_DONE",), timeout)
        return {"ok": bool(hit)}

    # ---------- Sesi verifikasi ----------
    def open_session(
        self,
        student_id: str,
        slot: Optional[int],
        ttl: float = DEFAULT_TTL,
        uids: Optional[list] = None,
    ) -> dict:
        """Buka sesi tunggu faktor kedua. `slot` boleh None (siswa kartu-saja)."""
        if slot is not None and not 1 <= slot <= 200:
            return {"ok": False, "error": "slot harus 1..200"}
        if slot is None and not uids:
            return {"ok": False, "error": "siswa belum enroll sidik jari maupun kartu"}
        with self._lock:
            self._session = {
                "state": "waiting",
                "student_id": student_id,
                "slot": slot,
                "uids": list(uids or ()),
                "method": None,
                "attempts": 0,
                "reason": None,
                "matched_slot": None,
                "matched_uid": None,
                "score": None,
                "opened_at": time.time(),
                "deadline": time.time() + ttl,
            }
            self._new.notify_all()
        return {"ok": True, **self.session()}

    CARD_WINDOW = 15.0  # Jendela tempel kartu saat enroll (detik)

    def open_card(self, student_id: str) -> dict:
        """Minta firmware membuka jendela daftar kartu; hasil via `card_status()`."""
        if not self._send("CARD"):
            return {"ok": False, "error": "serial tidak terhubung"}
        with self._lock:
            self._card = {
                "student_id": student_id,
                "stage": "sending",
                "ok": None,
                "uid": None,
                "started_at": time.time(),
                "deadline": time.time() + self.CARD_WINDOW,
            }
        return {"started": True, **self.card_status()}  # kunci `started`, bukan `ok` - card_status() punya `ok` sendiri (None saat menunggu)

    def card_status(self) -> dict:
        with self._lock:
            c = dict(self._card) if self._card else {}
            if c.get("stage") in ("sending", "waiting") and time.time() >= c.get("deadline", 0):
                c.update(stage="done", ok=False)
                self._card = dict(c)
            return c

    def cancel_card(self) -> dict:
        self._send("CANCEL")
        with self._lock:
            if self._card and self._card.get("ok") is None:
                self._card.update(stage="done", ok=False)
            return dict(self._card) if self._card else {}

    def session(self) -> dict:
        with self._lock:
            s = dict(self._session)
            if s.get("state") == "waiting" and time.time() >= s.get("deadline", 0):
                s.update(state="expired", reason="timeout")
                self._session = dict(s)
            if s.get("state") == "waiting":
                s["remaining_s"] = round(s["deadline"] - time.time(), 1)
            return s

    def cancel_session(self) -> dict:
        with self._lock:
            if self._session.get("state") in ("waiting", "verified"):
                # `verified` ikut dikonsumsi supaya bukti 2FA tidak bisa dipakai dua kali
                self._session = {**self._session, "state": "cancelled", "reason": "cancelled"}
            self._new.notify_all()
            return dict(self._session)

    # ---------- Status untuk UI ----------
    def status(self) -> dict:
        with self._lock:
            return {
                "connected": self.connected,
                "port": self.port,
                "baud": self.baud,
                "firmware": self.firmware,
                "sensor_ok": self.sensor_ok,
                "template_count": self.template_count,
                "last_event": self.last_event,
                "ignored_matches": self.ignored_matches,
                "last_card": self.last_card,
                "rfid": self.last_rfid,
                "card": self.card_status(),
                "enroll": dict(self._enroll) if self._enroll else None,
                "session": self.session(),
                "flame": dict(self.flame) if self.flame else None,
            }


def _float_env(name: str, default: float) -> float:
    try:
        return float(os.environ.get(name, default))
    except ValueError:
        return default


def _post_json(url: str, payload: dict) -> None:
    """POST JSON via stdlib; error HTTP/urllib dilempar agar worker retry."""
    req = urllib.request.Request(
        url,
        data=json.dumps(payload).encode(),
        headers={"Content-Type": "application/json"},
        method="POST",
    )
    with urllib.request.urlopen(req, timeout=3.0) as resp:
        resp.read()


def _int(args: list[str], idx: int, default: int) -> int:
    try:
        return int(args[idx])
    except (IndexError, ValueError):
        return default


bridge = FingerprintBridge()  # Dibagi seluruh proses; `start()` dipanggil server
