"""Unit test logika baru face_engine.py — tanpa webcam/model sungguhan.

Cakup:
1. Multi-template (K, 128): set_student_embeddings menimpa bersih; enroll_embedding FIFO.
2. Kompatibilitas mundur: file .npz lama 1D (128,) tetap dibaca & dikenali.
3. recognize(): max antar-template, threshold, margin antar-siswa.
4. face_quality(): lolos di luar tengah (kasus nyata cx=0.38, cy=0.68),
   tolak partial_face & face_too_small, norm_box dalam [0, 1].

Jalankan:  python apps/face-service/test_face_engine.py
"""

import os
import sys
import tempfile
import types

import numpy as np
import urllib.request

# --- Stub cv2 + matikan unduhan model: face_engine butuh 2 objek ONNX saat import,
# --- tapi logika yang diuji (template/threshold/geometri) murni NumPy.
_HERE = os.path.dirname(os.path.abspath(__file__))


def _cos(a, b):
    a = np.asarray(a, dtype=np.float64).ravel()
    b = np.asarray(b, dtype=np.float64).ravel()
    n = float(np.linalg.norm(a) * np.linalg.norm(b))
    return float(a @ b / n) if n > 0 else 0.0


_fake_recognizer = types.SimpleNamespace(
    alignCrop=lambda frame, face: np.zeros((112, 112, 3), np.uint8),
    feature=lambda aligned: np.zeros((1, 128), np.float32),
    match=lambda a, b, mode: _cos(a, b),
)
_fake_detector = types.SimpleNamespace(create=lambda *a, **k: object())
_fake_recognizer_cls = types.SimpleNamespace(create=lambda *a, **k: _fake_recognizer)
sys.modules["cv2"] = types.SimpleNamespace(
    FaceDetectorYN=_fake_detector,
    FaceRecognizerSF=_fake_recognizer_cls,
    FaceRecognizerSF_FR_COSINE=0,
    resize=lambda *a, **k: None,
)
_orig_urlretrieve = urllib.request.urlretrieve
urllib.request.urlretrieve = lambda url, path: None  # jangan unduh model saat uji

sys.path.insert(0, _HERE)
import face_engine as fe  # noqa: E402

urllib.request.urlretrieve = _orig_urlretrieve  # kembalikan bila modul lain butuh

TOTAL = [0]
FAILED = []


def check(name, cond, detail=""):
    TOTAL[0] += 1
    print(f"{'PASS' if cond else 'FAIL'}  {name}" + (f"  [{detail}]" if detail and not cond else ""))
    if not cond:
        FAILED.append(name)


def _e1e2():
    e1 = np.zeros(128, np.float32)
    e1[0] = 1.0
    e2 = np.zeros(128, np.float32)
    e2[1] = 1.0
    return e1, e2


def _ang(e1, e2, deg):
    t = np.deg2rad(deg)
    return (np.cos(t) * e1 + np.sin(t) * e2).astype(np.float32)


# --- 1. Konstanta baru ---
check("THRESHOLD == 0.37", fe.THRESHOLD == 0.37, f"got {fe.THRESHOLD}")
check("THRESHOLD > 0.363 (default SFace)", fe.THRESHOLD > 0.363)
check("MARGIN == 0.08", fe.MARGIN == 0.08)
check("DET_WIDTH == 320", fe.DET_WIDTH == 320, f"got {fe.DET_WIDTH}")
check("DET_SCORE_THRESHOLD == 0.70", fe.DET_SCORE_THRESHOLD == 0.70)
check("MAX_TEMPLATES == 10", fe.MAX_TEMPLATES == 10)
check("MIN_FACE_HEIGHT_RATIO == 0.10", fe.MIN_FACE_HEIGHT_RATIO == 0.10)

# --- 2. _normalize_templates ---
n1 = fe._normalize_templates(np.ones(128, np.float32))
check("1D (128,) -> (1, 128)", n1.shape == (1, 128), f"got {n1.shape}")
check("1D ternormalisasi L2", abs(float(np.linalg.norm(n1[0])) - 1.0) < 1e-5)
n2 = fe._normalize_templates(np.stack([np.ones(128), np.zeros(128)]))
check("baris ber-norm 0 dibuang", n2.shape == (1, 128), f"got {n2.shape}")
check("dtype float32", n2.dtype == np.float32, f"got {n2.dtype}")
check("kosong -> (0, 128)", fe._normalize_templates([]).shape == (0, 128))

# --- 3. set_student_embeddings: timpa bersih, cap 10 ---
db = {}
e1, e2 = _e1e2()
fe.set_student_embeddings(db, "A", [e1, e2])
check("2 template tersimpan (2, 128)", db["A"].shape == (2, 128), f"got {db['A'].shape}")
fe.set_student_embeddings(db, "A", [e2])  # re-enroll menimpa
check("re-enroll menimpa bersih (1, 128)", db["A"].shape == (1, 128), f"got {db['A'].shape}")
check("isi = template baru yg dinormalisasi", bool(np.allclose(db["A"][0], e2)))
fe.set_student_embeddings(db, "A", [e1] * 25)
check("cap MAX_TEMPLATES", db["A"].shape == (fe.MAX_TEMPLATES, 128), f"got {db['A'].shape}")
n_before = db["A"].copy()
fe.set_student_embeddings(db, "A", [])  # sesi kosong: jangan rusak data lama
check("sesi kosong tidak merusak data", bool(np.array_equal(db["A"], n_before)))

# --- 4. enroll_embedding: FIFO ---
db2 = {}
vecs = [_ang(e1, e2, d) for d in range(0, 13 * 10, 10)]  # 13 sudut berbeda
for v in vecs:
    fe.enroll_embedding(db2, "B", v)
check("FIFO cap 10", db2["B"].shape == (10, 128), f"got {db2['B'].shape}")
check("slot terlama dibuang (head = sampel ke-4)",
      bool(np.allclose(db2["B"][0], vecs[3] / np.linalg.norm(vecs[3]), atol=1e-5)))
check("terbaru di ekor", bool(np.allclose(db2["B"][-1], vecs[-1] / np.linalg.norm(vecs[-1]), atol=1e-5)))
db2b = {}
fe.enroll_embedding(db2b, "C", np.zeros(128, np.float32))
check("vektor nol diabaikan", "C" not in db2b or db2b["C"].shape[0] == 0)

# --- 5. Kompatibilitas mundur .npz lama 1D ---
with tempfile.TemporaryDirectory() as tmp:
    legacy = os.path.join(tmp, "legacy.npz")
    np.savez(legacy, SISWA_LAMA=np.arange(128, dtype=np.float32) + 1.0)
    old_path = fe.DB_PATH
    fe.DB_PATH = legacy
    try:
        db3 = fe.load_db()
        check("npz lama 1D terbaca", "SISWA_LAMA" in db3)
        check("npz lama naik ke (1, 128)", db3["SISWA_LAMA"].shape == (1, 128),
              f"got {db3['SISWA_LAMA'].shape}")
        probe = (np.arange(128, dtype=np.float32) + 1.0) * 3.0  # searah -> cosine 1.0
        name, score = fe.recognize(probe, db3)
        check("recognize cocok dgn entri lama", name == "SISWA_LAMA" and score > 0.99,
              f"got {name} {score}")
        # roundtrip 2D baru tetap utuh
        fe.set_student_embeddings(db3, "BARU", [e1, e2])
        fe.save_db(db3)
        db4 = fe.load_db()
        check("roundtrip 2D utuh", db4["BARU"].shape == (2, 128),
              f"got {db4['BARU'].shape}")
    finally:
        fe.DB_PATH = old_path

# --- 6. recognize(): max antar-template + threshold + margin ---
db5 = {}
fe.set_student_embeddings(db5, "A", [_ang(e1, e2, 0), _ang(e1, e2, 40)])  # frontal + miring 40
fe.set_student_embeddings(db5, "B", [_ang(e1, e2, 120)])
tilted = _ang(e1, e2, 41)  # miring ~ template ke-2 A, jauh dari template ke-1 (cos 40 = 0.77)
name, score = fe.recognize(tilted, db5)
check("miring cocok via max template A", name == "A" and score > 0.95, f"got {name} {score}")
unknown = _ang(e1, e2, 200)  # jauh dari semua template
name_u, score_u = fe.recognize(unknown, db5)
check("asing di bawah threshold -> None", name_u is None and score_u < fe.THRESHOLD,
      f"got {name_u} {score_u}")
mid = _ang(e1, e2, 10)  # cos vs A1 = 0.985, vs A2? A templates 0 & 40 -> ambil A saja; vs B(120)?
# Uji margin eksplisit: A=[0 deg], B=[20 deg], probe di 10 deg -> beda ~0.0 < 0.08
db6 = {}
fe.set_student_embeddings(db6, "A", [_ang(e1, e2, 0)])
fe.set_student_embeddings(db6, "B", [_ang(e1, e2, 20)])
name_m, score_m = fe.recognize(_ang(e1, e2, 10), db6)
check("terlalu mirip 2 siswa -> ambiguous None", name_m is None and score_m >= fe.THRESHOLD,
      f"got {name_m} {score_m}")
name_e, score_e = fe.recognize(e1, {})
check("db kosong -> (None, -1.0)", name_e is None and score_e == -1.0, f"got {name_e} {score_e}")
name_db, score_db = fe.recognize(np.zeros(128, np.float32), db5)
check("input nol -> None", name_db is None, f"got {name_db} {score_db}")

# --- 7. face_quality(): posisi bebas, rasio tinggi, norm_box ---
def _face(x, y, w, h):
    row = np.zeros(15, np.float32)  # [x, y, w, h, 10 landmark, skor]
    row[:4] = [x, y, w, h]
    row[4:14] = 1.0
    row[14] = 0.99
    return row


for (W, H, bw, bh) in [(320, 180, 60, 60), (1280, 720, 200, 200)]:
    # Kasus nyata oval_log.csv: pusat (0.38, 0.68) — di luar tengah tapi utuh di frame.
    cx, cy = 0.38 * W, 0.68 * H
    frame = np.zeros((H, W, 3), np.uint8)
    q = fe.face_quality(frame, _face(cx - bw / 2, cy - bh / 2, bw, bh))
    check(f"luar tengah lolos {W}x{H}", bool(q["in_frame"]) and bool(q["size_ok"]), str({k: q[k] for k in ("in_frame", "size_ok", "in_guide")}))
    nb = q["norm_box"]
    check(f"norm_box dalam [0,1] {W}x{H}",
          len(nb) == 4 and all(0.0 <= v <= 1.0 for v in nb), str(nb))
    check(f"field lama utuh {W}x{H}",
          all(k in q for k in ("in_frame", "in_guide", "oval_need", "coverage", "box")))

frame = np.zeros((720, 1280, 3), np.uint8)
q_cut = fe.face_quality(frame, _face(-100, 300, 200, 200))  # terpotong tepi kiri
check("partial_face: in_frame False", not q_cut["in_frame"])
q_far = fe.face_quality(frame, _face(540, 310, 100, 10))  # bh/h = 0.014 < 0.10
check("face_too_small: size_ok False, in_frame True",
      bool(q_far["in_frame"]) and not q_far["size_ok"])
q_edge = fe.face_quality(frame, _face(0, 0, 200, 200))  # tepat di sudut: masih toleransi
check("toleransi tepi 2% lolos", bool(q_edge["in_frame"]))

print(f"\n{TOTAL[0] - len(FAILED)}/{TOTAL[0]} checks passed.")
sys.exit(1 if FAILED else 0)
