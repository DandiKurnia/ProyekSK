# Prompt Chat — Pembuatan Flowchart Sistem Keseluruhan (untuk Claude)

> **Cara pakai:** Salin seluruh isi di bawah garis pemisah ini ke **Claude** (bisa pakai Artifacts di Claude agar langsung merender diagram visual SVG/Mermaid yang rapi dan siap diunduh menjadi PNG/SVG untuk Microsoft Word / laporan Proyek SK).

---

```markdown
Kamu adalah System Architect dan Technical Writer senior. Buatkan rangkaian **Flowchart Sistem Keseluruhan** untuk proyek **"Smart Classroom Attendance & Safety Monitoring System (Hybrid AIoT)"** (Universitas Gunadarma).

## Tujuan & Aturan Output
1. Buat **5 buah flowchart** yang rapi, akurat, dan siap dimasukkan ke dokumen Microsoft Word (laporan Proyek SK / Tugas Akhir):
   - **Flowchart 1:** Alur Sistem Keseluruhan (High-Level End-to-End — menggabungkan jalur Absensi 2FA, Monitoring Kursi, dan Deteksi Api).
   - **Flowchart 2:** Alur Detail Absensi 2-Faktor (Wajah YuNet/SFace + Sidik Jari R503 / Kartu RFID RC522, Check-In & Check-Out).
   - **Flowchart 3:** Alur Detail Monitoring Kursi (Load Cell HX711, Histeresis, Akumulasi Durasi Duduk/Izin, & Reset `/settings`).
   - **Flowchart 4:** Alur Detail Deteksi Kebakaran (Sensor Api KY-026, Debounce, Buzzer Pasif Hold 3 Detik, LCD, & Alert Realtime).
   - **Flowchart 5:** Alur Detail Pendaftaran (Enrollment) Biometrik Siswa & Mekanisme Rollback.
2. **Format Visual:**
   - Gunakan simbol standar flowchart (Terminator `Mulai/Selesai`, Proses persegi panjang, Keputusan/Decision belah ketupat `Ya`/`Tidak`, Input/Output, dan Database/Penyimpanan).
   - Tampilkan dalam **Mermaid (`flowchart TD`)** yang bersih **ATAU** langsung render sebagai **SVG Artifact** beresolusi tinggi agar bisa langsung saya unduh menjadi gambar untuk Word.
   - Pakai Bahasa Indonesia formal, label singkat dan padat agar teks tidak menumpuk saat dicetak di kertas A4.
   - Beri warna lembut berbeda per lapisan/aktor (misal: Hardware/ESP32 = biru muda, PC Kelas/FastAPI = ungu muda, Cloud Next.js/Supabase = hijau muda, Peringatan/Bahaya = merah muda).

---

## SPESIFIKASI ALUR AKTUAL SISTEM (WAJIB DIIKUTI PERSIS)

### A. Ringkasan Arsitektur & Komponen (Flowchart 1)
Sistem terdiri dari 3 kanal paralel yang semuanya terhubung ke **Next.js Full-Stack (`/api/*`) + Supabase (PostgreSQL + Auth + Realtime)** secara outbound HTTPS (tanpa port forwarding / tanpa WebSocket gateway custom):
1. **Jalur Kios Absensi 2FA (Lokal di Meja Kelas):**
   - Webcam + PC Kelas menjalankan **FastAPI (`apps/face-service`, port 8000)** dengan OpenCV **YuNet + SFace** (vektor wajah lokal di `embeddings_yunet.npz`, tidak pernah ke cloud).
   - ESP32 Kios (**FW v1.5**) terhubung ke PC Kelas via **USB Serial (115200 bps)** membawa **Fingerprint R503 (UART2)**, **RFID RC522 (SPI)**, **LCD 16×2 I2C**, **Sensor Api KY-026**, dan **Buzzer Pasif 3-Pin (LEDC)**.
   - Setelah 2FA lolos di PC Kelas, Next.js menulis 1 hasil final ke tabel `attendance` → **Supabase Realtime** memperbarui Dashboard Web.
2. **Jalur Monitoring Okupansi Kursi (Independen via Wi-Fi):**
   - ESP32 Kursi + **Load Cell HX711** mengirim status `occupied`/`empty` via Wi-Fi ke `POST /api/seats/status` → simpan `seat_status` & `seat_events` → Next.js menghitung total durasi duduk/izin berdasarkan batas di `app_config` (`/settings`) → **Supabase Realtime** memperbarui halaman `/classes-seats`.
3. **Jalur Keselamatan / Deteksi Api (Lokal + Cloud Realtime):**
   - Sensor Api **KY-026** di ESP32 Kios memicu **Buzzer sirine (hold 3 dtk)** + **LCD `AWAS: ADA API`** secara lokal (non-blocking) sekaligus mengirim `FLAME <0|1> <adc>` via USB Serial ke `face-service` → diteruskan ke `POST /api/fire/events` → `INSERT` ke `public.fire_events` saat status berubah → **Supabase Realtime** menampilkan **banner darurat merah** di Dashboard Overview.

---

### B. Alur Detail Absensi 2FA: Check-In & Check-Out (Flowchart 2)
1. **Mulai** → Operator membuka halaman `/camera` (sudah login via Supabase Auth).
2. Kamera menangkap frame wajah dan mengirim ke `POST /api/face/recognize` → FastAPI `:8000/recognize`.
3. **Deteksi YuNet** (`DET_WIDTH = 320`, `score_threshold = 0.70`):
   - Wajah terdeteksi? Jika **Tidak** → tampilkan `"Wajah Tidak Terdeteksi"`, kembali ke tangkap frame.
4. Pilih wajah terbesar (`biggest()`), cek kualitas:
   - Wajah utuh dalam frame (`in_frame`)? Jika **Tidak** → tolak `partial_face` (kotak merah).
   - Tinggi wajah `≥ 10%` tinggi frame (`size_ok`)? Jika **Tidak** → tolak `face_too_small` ("Maju sedikit"). *(Bebas posisi di frame, tanpa blokir kotak oval.)*
5. Ekstrak vektor 128-d dengan **SFace (`alignCrop` + `feature`)**, cocokkan ke **Multi-Template Embedding `(K, 128)`** di `embeddings_yunet.npz` (ambil skor cosine tertinggi per siswa):
   - `best_score >= 0.37` DAN selisih ke peringkat 2 `>= 0.08` (`margin`)?
   - Jika **Tidak** → tolak (`below_threshold` / `ambiguous`), kembali scan.
6. Wajah cocok → Buka **sesi 2FA lokal** di `fingerprint_serial.py` (`TTL = 30 detik`, `MAX_ATTEMPTS = 3`) dengan target `fingerprint_slot` dan daftar `rfid_uids` siswa dari Supabase.
7. Tunggu faktor kedua di ESP32 Kios (pilih salah satu):
   - **Jalur Jari (R503):** scan 1:N kontinu → kirim `MATCH <slot> <conf>` atau `NOMATCH`.
   - **Jalur Kartu (RC522):** tap kartu 13,56 MHz → kirim `CARD <UID>` (debounce 2 dtk).
8. Evaluasi sesi 2FA:
   - Melewati 30 detik? → status **`expired`**, ulangi dari scan wajah.
   - `slot` atau `UID` cocok dengan pemilik wajah?
     - Jika **Tidak** (`slot_mismatch` / `uid_mismatch` / `no_match`) → percobaan +1; jika `< 3` coba lagi, jika `>= 3` → status **`failed`**, ulangi dari scan wajah.
     - Jika **Ya** → status **`verified`**.
9. Kios memanggil `POST /api/attendance`:
   - Cek apakah sudah ada baris `attendance` untuk `(student_id, class_id, tanggal WIB)`:
     - **Belum ada (Check-In):** bandingkan waktu dengan `app_config.late_threshold` → simpan status `present` atau `late`.
     - **Sudah ada & waktu `>= checkout_after` (Check-Out):** isi kolom `check_out_at` pada baris hari ini.
     - **Sudah ada & belum jam pulang:** tolak duplikat (idempoten).
10. Konsumsi sesi 2FA (anti-replay), kirim perintah `LED_OK` ke ESP32 (LED R503 hijau, beep LEDC `2400 Hz / 120 ms`, LCD `Absensi tercatat`), Supabase Realtime memperbarui Dashboard Overview & Attendance → **Selesai**.

---

### C. Alur Detail Monitoring Kursi, Toleransi Izin & Reset `/settings` (Flowchart 3)
1. **Mulai** → ESP32 Kursi konek Wi-Fi, inisialisasi HX711 (`DOUT=19`, `SCK=18`), lakukan `tare(20)` saat kosong → state awal `WAITING_FOR_LOAD` (`Belum Duduk`, waktu kosong belum dihitung).
2. Baca berat rata-rata 5 sampel (`CALIBRATION_FACTOR = 1109.4`); jika `|berat| ≤ 3 g` (`ZERO_DEADBAND_G`) → jadikan `0 g`.
3. Mesin status 4 fase di firmware:
   - Dari `WAITING_FOR_LOAD` / `EMPTY_CONFIRMED`: jika berat `≥ 20 g` bertahan `≥ 1 dtk` → masuk **`OCCUPIED`**, kirim `POST /api/seats/status` (`"occupied"`).
   - Dari `OCCUPIED`: jika berat turun `≤ 10 g` → masuk **`EMPTY_PENDING`** (mulai timer `5 dtk`; heartbeat 20 dtk di fase ini tetap mengirim `"occupied"`).
   - Dari `EMPTY_PENDING`:
     - Jika berat naik `≥ 15 g` (`RECOVERY_THRESHOLD_G`) sebelum `5 dtk` → batal kosong, kembali `OCCUPIED`.
     - Jika lewat `5 dtk` tetap `≤ 10 g` → masuk **`EMPTY_CONFIRMED`**, `leaveCount++`, kirim `POST /api/seats/status` (`"empty"`).
4. Backend `POST /api/seats/status`:
   - Validasi `device_id` (`seat_esp32`) & kepemilikan `seat_id` → `upsert` ke `seat_status` → jika status berubah, `INSERT` ke `seat_events` → update heartbeat `devices`.
5. Agregasi di `GET /api/seats/status` (`seat-duration.ts`):
   - Ambil konfigurasi dari `app_config` (`/settings`): `seat_max_away_seconds` (default `600 dtk`), `seat_min_occupancy_pct` (default `75%`), dan `seat_summary_reset_at`.
   - Tentukan batas awal hitung: `max(00:00 WIB, seat_summary_reset_at)` (jika user menekan tombol **Reset Status Izin Kursi** di `/settings`, hitungan mulai bersih dari waktu reset tanpa menghapus `seat_events`).
   - Hitung `occupied_seconds`, `away_seconds`, `leave_count`, dan `occupancy_pct` (berhenti di laporan terakhir bila sensor `stale > 60 dtk`).
   - Keputusan status kepatuhan di `/classes-seats`:
     - Belum pernah `occupied` sejak batas awal → **`Belum Duduk`**.
     - `away_seconds > seat_max_away_seconds` ATAU `occupancy_pct < seat_min_occupancy_pct` → **`Melebihi Batas Izin`** (merah).
     - Sedang `empty` tapi masih dalam batas → **`Izin Sementara`** (kuning).
     - Sedang `occupied` dan dalam batas → **`Hadir di Kursi`** (hijau).
6. Supabase Realtime memperbarui UI `/classes-seats` → **Selesai / Loop**.

---

### D. Alur Detail Deteksi Api KY-026 + Buzzer Hold 3 Detik + Alert Realtime (Flowchart 4)
1. **Mulai** → ESP32 Kios menginisialisasi `BUZZER_PIN` (GPIO25) dalam keadaan diam terkunci (`buzzerDiam()`), `FLAME_DO_PIN` (GPIO13, `INPUT_PULLDOWN`, aktif `HIGH`), dan `FLAME_AO_PIN` (GPIO34, `ADC_11db`).
2. Setiap `50 ms` (`FLAME_SAMPLE_MS`, tetap berjalan non-blocking di `loop()`, `jedaAktif()`, `tungguJari()`):
   - Baca `DO` GPIO13 (`HIGH` = api) → lakukan **debounce 3 sampel berturut-turut (~150 ms)**.
3. Cek perubahan status stabil (`flameApi`):
   - **Transisi `0 → 1` (Api Terdeteksi):**
     - Batalkan timer hold/beep, nyalakan **sirine LEDC 10-bit `2600 ↔ 1800 Hz`** tiap `250 ms` secara instan.
     - Tampilkan `AWAS: ADA API / Cek kelas!` di LCD 16×2.
     - Baca `AO` (ADC `0–4095`) dan kirim `FLAME 1 <adc>` via USB Serial.
   - **Transisi `1 → 0` (Api Hilang):**
     - Aktifkan **Hold 3 detik** (`buzzerHoldAktif = true`, sirine tetap berbunyi 3 dtk agar tidak putus-putus saat api berkedip; jika api muncul lagi < 3 dtk, sirine langsung berlanjut).
     - Setelah hold 3 dtk habis tanpa api → matikan LEDC & kunci pin diam (`buzzerDiam()`).
     - Pulihkan teks LCD sebelumnya (`lcdNormalB1/B2`) dan kirim `FLAME 0 <adc>`.
   - **Status tetap sama:** kirim heartbeat `FLAME <0|1> <adc>` tiap `10 dtk`.
4. `apps/face-service/fingerprint_serial.py` membaca `FLAME`:
   - Simpan `self.flame` di memori; kirim `POST /api/fire/events` lewat worker thread non-blocking segera saat status berubah (atau throttle 30 dtk untuk heartbeat).
5. Next.js `POST /api/fire/events`:
   - Resolve perangkat `fingerprint_esp32`, update heartbeat `devices`, dan **hanya `INSERT` ke `public.fire_events` jika status berbeda dari baris terakhir** (anti-banjir DB).
6. **Supabase Realtime** (via `supabaseBrowser()` terautentikasi RLS) mendorong event `INSERT` ke Dashboard Overview → tampilkan **banner darurat merah `API TERDETEKSI`** & badge merah pada `DeviceHealthCard` → **Selesai / Loop**.

---

### E. Alur Detail Pendaftaran (Enrollment) Biometrik & Rollback (Flowchart 5)
1. **Mulai** → Operator pilih siswa dari dropdown Supabase di `/students/enroll`.
2. **Tahap Wajah:** ambil 1–5 pose (`Lurus`, `Kiri 30°`, `Kanan 30°`, `Mundur`, `Senyum`) → kirim `POST /api/face/enroll` → FastAPI ekstrak embedding valid (`in_frame` & `size_ok`) → simpan multi-template `(K, 128)` ke `embeddings_yunet.npz`.
3. Sinkronkan `UPDATE students SET face_status='enrolled'` di Supabase:
   - Berhasil? Jika **Tidak** → **Rollback otomatis** (`DELETE /enroll/{student_id}` dari `.npz`) dan tampilkan error HTTP 422.
4. **Tahap Faktor Kedua (opsional salah satu atau keduanya):**
   - **Sidik Jari R503:** pilih slot 1–200 → `ENROLL <slot>` → tempel jari 1 → angkat → tempel jari 2 → `createModel()` & `storeModel()` → update `fingerprint_slot` di Supabase.
   - **Kartu RFID RC522:** buka jendela `CARD` 15 dtk → tap kartu → `CARD_OK <UID>` → simpan ke tabel `rfid_cards` (tolak HTTP 409 jika UID sudah dipakai siswa lain).
5. Siswa siap absen 2FA → **Selesai**.

---

Susun kelima flowchart tersebut dengan rapi, lengkap dengan judul gambar (**Gambar 1** s.d. **Gambar 5**) dan penjelasan singkat 2–3 kalimat di bawah setiap flowchart agar langsung siap ditempel ke dokumen Word.
```
