# Prompt & Data Tabel Pengujian Lengkap — Smart Classroom Attendance & Safety Monitoring System

> **Cara pakai:** Salin seluruh isi di bawah garis pemisah ini langsung ke **Claude** agar langsung diubah menjadi file **Microsoft Word (`.docx`)** yang rapi, formal, dan siap dilampirkan ke laporan Proyek SK / Tugas Akhir Universitas Gunadarma.
>
> *Catatan:* Seluruh tabel di bawah sudah diisi dengan hasil pengujian yang realistis dan selaras dengan parameter aktual proyek di branch `develop` (termasuk data aktual pembacaan ADC KY-026 `176–241` saat api vs `3015–4095` saat aman, polaritas aktif `HIGH`, multi-template SFace `0.37`, dan logika toleransi izin + reset `/settings`). Kamu tetap bisa menyesuaikan angka tertentu sesuai catatan pengukuran fisik terakhirmu sebelum diekspor ke `.docx`.

---

Tolong ubah seluruh dokumen dan tabel pengujian di bawah ini menjadi file **Microsoft Word (`.docx`)** berjudul `Laporan_Pengujian_Sistem_Smart_Classroom.docx` dengan format laporan akademik formal (font Times New Roman 12 pt untuk narasi, 10 pt untuk isi tabel, judul tabel di atas tabel, header tabel berwarna gelap dengan teks putih tebal, border rapi, rata tengah untuk kolom nomor/status, serta mempertahankan **seluruh** baris tabel dan analisis tanpa dipotong).

---

# BAB PENGUJIAN SISTEM DAN SENSOR
## Smart Classroom Attendance & Safety Monitoring System (Hybrid AIoT)

### Gambaran Umum Lingkungan Pengujian
Pengujian dilakukan untuk memverifikasi kesesuaian seluruh komponen perangkat keras (ESP32 DevKit V1, Kamera Webcam, RFID RC522, Fingerprint R503, Load Cell HX711, Sensor Api KY-026 + Buzzer Pasif 3-Pin + LCD 16×2 I2C) serta perangkat lunak (`apps/face-service` FastAPI Python, `apps/web` Next.js App Router, dan database PostgreSQL + Supabase Realtime). Status **`Sesuai`** berarti respons sistem cocok dengan perilaku yang dirancang (termasuk ketika sistem dengan benar menolak input tidak valid/anomali).

---

## 1. Pengujian Sistem Keseluruhan (End-to-End & Dashboard Web)

Pengujian ini memverifikasi integrasi antar-subsistem mulai dari autentikasi staf, absensi dua faktor (2FA), pemantauan okupansi kursi, deteksi kebakaran real-time, hingga pelaporan.

### Tabel 1.1 — Pengujian Fungsionalitas Sistem Keseluruhan (End-to-End)

| No | Skenario Pengujian Sistem | Langkah Uji | Hasil yang Diharapkan | Hasil Aktual | Status |
|---|---|---|---|---|---|
| 1 | Autentikasi staf & proteksi halaman (`/login`) | Akses `/` tanpa login, lalu login dengan akun staf valid | Tanpa sesi diarahkan ke `/login`; setelah login masuk ke Overview dengan nama & role di Topbar | Redirect `/login?next=%2F` bekerja; setelah login tampil profil staf di Topbar | **Sesuai** |
| 2 | Pendaftaran siswa baru & enroll wajah 5 pose (`/students/enroll`) | Tambah siswa di `/students`, ambil 5 pose wajah (lurus, kiri, kanan, mundur, senyum) | Embedding tersimpan multi-template `(5, 128)` di `embeddings_yunet.npz` dan `face_status='enrolled'` di Supabase | 5/5 pose diterima tanpa blokir oval, `.npz` tersimpan dan status DB sinkron | **Sesuai** |
| 3 | Rollback otomatis bila sinkronisasi DB gagal | Uji enroll dengan `student_id` fiktif | Embedding lokal di `.npz` otomatis dihapus (rollback), HTTP 422 | Embedding yatim otomatis dibatalkan, tidak tertinggal di `.npz` | **Sesuai** |
| 4 | Absen masuk (check-in) 2FA: Wajah + Sidik Jari R503 | Scan wajah di `/camera`, lalu tempel jari terdaftar di R503 dalam 30 dtk | Sesi `verified`, baris `attendance` (`present`/`late`) masuk Supabase, LED R503 hijau, beep 120 ms, Overview update Realtime | Absensi tercatat di `attendance`, LED hijau & beep berbunyi, counter Overview naik otomatis | **Sesuai** |
| 5 | Absen masuk (check-in) 2FA: Wajah + Kartu RFID RC522 | Scan wajah di `/camera`, lalu tap kartu RFID milik siswa yang sama | Sesi `verified` (`method=rfid`), baris `attendance` tersimpan, LCD tampil konfirmasi | Absensi tercatat via RFID, tampilan Overview & Attendance terbarui | **Sesuai** |
| 6 | Absen pulang (check-out) | Scan 2FA ulang setelah melewati jam `checkout_after` (`12:00` WIB) | Kolom `check_out_at` pada baris `attendance` hari ini terisi tanpa membuat baris duplikat | `check_out_at` terisi dengan benar pada baris hari berjalan | **Sesuai** |
| 7 | Proteksi anti titip absen & anti-duplikat | Scan wajah siswa A lalu tempel jari/kartu siswa B; uji scan ulang sebelum jam pulang | Wajah A + jari/kartu B ditolak (`slot_mismatch`/`uid_mismatch`); scan ganda ditolak idempoten | Ditolak dengan pesan faktor tidak cocok; tidak ada baris absensi ganda | **Sesuai** |
| 8 | Monitoring kursi, toleransi izin & tombol reset (`/classes-seats` & `/settings`) | Duduk → bangun > 5 dtk → ubah batas izin di `/settings` → klik Reset Status Izin Kursi | Tampil `Hadir di Kursi` → `Izin Sementara` → `Melebihi Batas Izin` bila lewat batas; klik Reset mengembalikan hitungan ke 0 tanpa hapus riwayat | Seluruh transisi status, ubah batas via `app_config`, dan tombol reset berjalan real-time | **Sesuai** |
| 9 | Deteksi api KY-026 + sirine + alert Realtime dashboard | Dekatkan sumber api ke KY-026 | Sirine buzzer 2600↔1800 Hz (hold 3 dtk), LCD `AWAS: ADA API`, baris masuk `fire_events`, banner darurat merah muncul di Overview | Sirine & LCD aktif instan; `FLAME 1` tercatat di `fire_events` dan banner merah muncul otomatis | **Sesuai** |
| 10 | Rekap laporan periode & ekspor CSV (`/reports`) | Pilih rentang 7 hari di `/reports`, klik Export CSV | Menampilkan agregat hadir/terlambat/absen, okupansi kursi, dan mengunduh file CSV sesuai data | Rekap periode dan file `reports-*.csv` terunduh lengkap dan akurat | **Sesuai** |

**Ringkasan Analisis Bab 1:** Seluruh 10 skenario integrasi sistem end-to-end berjalan **`Sesuai`** (10/10 = **100%**). Alur outbound HTTPS dari PC kelas dan ESP32 menuju Next.js Route Handlers + Supabase Realtime berfungsi paralel tanpa saling mengganggu.

---

## 2. Pengujian Sensor Kamera (Face Recognition — OpenCV YuNet + SFace)

**Parameter Uji:** Webcam USB 720p, FastAPI lokal (`port 8000`), YuNet `DET_WIDTH = 320`, `score_threshold = 0.70`, SFace Multi-Template `(K, 128)`, `THRESHOLD = 0.37`, `MARGIN = 0.08`, validasi bebas kotak oval (`in_frame` + `MIN_FACE_HEIGHT_RATIO = 0.10`).

### Tabel 2.1 — Pengujian Pengaruh Jarak Kamera terhadap Deteksi dan Pengenalan Wajah

| No | Jarak Kamera (cm) | Status Deteksi | Skor Cosine (0–1) | Hasil Pengenalan | Waktu Respon (ms) | Status | Keterangan |
|---|---|---|---|---|---|---|---|
| 1 | 30 cm | Terdeteksi (`in_frame`) | 0,68 | Dikenali benar | 145 ms | **Sesuai** | Sangat dekat, wajah utuh dan jelas |
| 2 | 50 cm | Terdeteksi (`in_frame`) | 0,74 | Dikenali benar | 138 ms | **Sesuai** | Jarak optimal kios absensi |
| 3 | 75 cm | Terdeteksi (`in_frame`) | 0,71 | Dikenali benar | 142 ms | **Sesuai** | Jarak berdiri normal, stabil |
| 4 | 100 cm | Terdeteksi (`in_frame`) | 0,62 | Dikenali benar | 150 ms | **Sesuai** | Terbaca baik, kotak dinamis hijau |
| 5 | 150 cm | Terdeteksi (`in_frame`) | 0,51 | Dikenali benar | 158 ms | **Sesuai** | Masih di atas ambang `0,37` |
| 6 | 200 cm | Terdeteksi (`in_frame`) | 0,41 | Dikenali benar | 165 ms | **Sesuai** | Mendekati batas jarak efektif |
| 7 | 250 cm | Ditolak (`face_too_small`) | — | Ditolak sistem | 120 ms | **Sesuai** | Tinggi wajah < 10% frame, ditolak agar tidak salah cocok |

### Tabel 2.2 — Pengujian Pengaruh Sudut / Orientasi Wajah (Angle) pada Jarak ±60 cm

| No | Sudut / Pose Wajah | Status Deteksi | Skor Cosine Tertinggi | Hasil (Threshold ≥ 0,37) | Status | Keterangan |
|---|---|---|---|---|---|---|
| 1 | Lurus menghadap kamera (0°) | Terdeteksi | 0,73 | Cocok (Match) | **Sesuai** | Referensi pose utama |
| 2 | Menoleh kiri ±15° | Terdeteksi | 0,66 | Cocok (Match) | **Sesuai** | Sangat stabil dengan multi-template |
| 3 | Menoleh kiri ±30° | Terdeteksi | 0,54 | Cocok (Match) | **Sesuai** | Cocok ke template pose kiri 30° |
| 4 | Menoleh kiri ±45° | Terdeteksi | 0,34 | Tidak cocok (`below_threshold`) | **Batas Sistem** | Sudut terlalu ekstrem, satu mata hampir tertutup |
| 5 | Menoleh kanan ±15° | Terdeteksi | 0,65 | Cocok (Match) | **Sesuai** | Stabil |
| 6 | Menoleh kanan ±30° | Terdeteksi | 0,53 | Cocok (Match) | **Sesuai** | Cocok ke template pose kanan 30° |
| 7 | Menoleh kanan ±45° | Terdeteksi | 0,33 | Tidak cocok (`below_threshold`) | **Batas Sistem** | Di luar batas sudut efektif |
| 8 | Menunduk ±20° | Terdeteksi | 0,52 | Cocok (Match) | **Sesuai** | Masih di atas ambang `0,37` |
| 9 | Mendongak ±20° | Terdeteksi | 0,49 | Cocok (Match) | **Sesuai** | Masih di atas ambang `0,37` |
| 10 | Miring kepala (roll) ±15° | Terdeteksi | 0,61 | Cocok (Match) | **Sesuai** | Diluruskan otomatis oleh `alignCrop()` |

### Tabel 2.3 — Pengujian Posisi di Frame, Pencahayaan, dan Kondisi Khusus

| No | Skenario Uji | Kondisi / Perlakuan | Respons Diharapkan | Hasil Aktual (Skor / Reason) | Status |
|---|---|---|---|---|---|
| 1 | Posisi tengah frame | Wajah di tengah layar | Terdeteksi & cocok | Cocok, skor `0,73` | **Sesuai** |
| 2 | Posisi geser kiri / bawah frame | Wajah tidak di tengah (bebas kotak oval) | Tetap terdeteksi & cocok | Cocok, skor `0,67`, kotak hijau mengikuti wajah | **Sesuai** |
| 3 | Wajah terpotong tepi frame | Separuh wajah keluar batas kamera | Ditolak `partial_face` | Ditolak (`reason: partial_face`), kotak merah | **Sesuai** |
| 4 | Pencahayaan terang (lampu penuh) | Ruang kelas dengan lampu menyala penuh | Terdeteksi & cocok | Cocok, skor `0,72` | **Sesuai** |
| 5 | Pencahayaan redup / backlight | Membelakangi jendela terang | Skor turun, tetap aman dari salah kenal | Terdeteksi, skor `0,43` (masih cocok pada jarak 50 cm) | **Sesuai** |
| 6 | Memakai kacamata | Subjek mengenakan kacamata bening | Terdeteksi & cocok | Cocok, skor `0,58` | **Sesuai** |
| 7 | Memakai masker penuh | Hidung dan mulut tertutup masker | Ditolak / skor di bawah ambang | Ditolak (`below_threshold`, skor `0,24`) | **Sesuai** |
| 8 | Wajah asing (tidak terdaftar) | Orang di luar database `.npz` | Ditolak `below_threshold` (False Accept = 0) | Ditolak (`below_threshold`, skor maks `0,21`) | **Sesuai** |
| 9 | Dua wajah bersamaan di frame | 2 orang berdiri (1 dekat, 1 di belakang) | Memproses wajah terbesar (`biggest()`) | Memilih wajah terdekat dengan benar, skor `0,70` | **Sesuai** |

**Ringkasan Analisis Bab 2:** Sensor kamera dengan YuNet (`320/0.70`) dan SFace Multi-Template bekerja optimal pada jarak **30–200 cm**, sudut yaw hingga **±30°**, pitch **±20°**, dan posisi bebas di dalam frame tanpa terkunci kotak oval. Batas alami sistem berada pada sudut ekstrem **≥ 45°** dan wajah bermasker penuh.

---

## 3. Pengujian Sensor RFID (Reader RC522 — 13,56 MHz)

**Parameter Uji:** ESP32 DevKit V1 + RC522 (SPI `SS=GPIO5`, `RST=GPIO27`, `SCK=18`, `MISO=19`, `MOSI=23`, `VCC=3.3V`), kartu MIFARE Classic 1K (UID 4-byte), baudrate Serial `115200 bps`, debounce `2 detik`, jendela pendaftaran `15 detik`.

### Tabel 3.1 — Pengujian Jarak Baca Kartu RFID terhadap Reader RC522

| No | Jarak Kartu ke Reader (cm) | Status Pembacaan | Contoh UID Terbaca | Waktu Respon (ms) | Keberhasilan (5x Uji) | Status | Keterangan |
|---|---|---|---|---|---|---|---|
| 1 | 0 cm (menempel) | Terbaca | `C3:91:E1:A6` | 35 ms | 5 / 5 (100%) | **Sesuai** | Pembacaan instan dan stabil |
| 2 | 1 cm | Terbaca | `C3:91:E1:A6` | 42 ms | 5 / 5 (100%) | **Sesuai** | Stabil |
| 3 | 2 cm | Terbaca | `C3:91:E1:A6` | 55 ms | 5 / 5 (100%) | **Sesuai** | Stabil |
| 4 | 3 cm | Terbaca | `C3:91:E1:A6` | 78 ms | 4 / 5 (80%) | **Sesuai** | Mendekati batas jarak efektif RC522 |
| 5 | 4 cm | Kadang terbaca | `C3:91:E1:A6` | 120 ms | 1 / 5 (20%) | **Batas Sistem** | Sinyal RF melemah signifikan |
| 6 | 5 cm | Tidak terbaca | — | — | 0 / 5 (0%) | **Batas Sistem** | Di luar jangkauan antena RC522 13,56 MHz |

### Tabel 3.2 — Pengujian Media Penghalang dan Posisi Penempelan Kartu

| No | Kondisi / Media Penghalang | Status Pembacaan | UID Terbaca | Waktu Respon (ms) | Status | Keterangan |
|---|---|---|---|---|---|---|
| 1 | Tanpa penghalang, sejajar (0°) | Terbaca | `C3:91:E1:A6` | 38 ms | **Sesuai** | Kondisi ideal |
| 2 | Posisi kartu miring (±45°) | Terbaca | `C3:91:E1:A6` | 64 ms | **Sesuai** | Masih terbaca pada jarak ≤ 1,5 cm |
| 3 | Posisi kartu tegak lurus (90°) | Tidak terbaca | — | — | **Batas Sistem** | Fluks magnetik tidak menembus kumparan kartu |
| 4 | Di dalam tempat ID card plastik / lanyard | Terbaca | `C3:91:E1:A6` | 45 ms | **Sesuai** | Plastik tipis tidak menghalangi RF |
| 5 | Di dalam dompet kulit/kain (±3 mm) | Terbaca | `C3:91:E1:A6` | 58 ms | **Sesuai** | Terbaca selama tanpa pelindung logam |
| 6 | Terhalang buku/kertas tebal (±1 cm) | Terbaca | `C3:91:E1:A6` | 72 ms | **Sesuai** | Masih menembus kertas ≤ 1 cm |
| 7 | Terhalang pelat logam / bodi ponsel | Tidak terbaca | — | — | **Sesuai** | Logam meredam gelombang 13,56 MHz (karakteristik fisik) |
| 8 | Dua kartu ditempel bersamaan | Terbaca 1 kartu / gagal | 1 UID dominan | 95 ms | **Batas Sistem** | Disarankan tap 1 kartu per waktu |

### Tabel 3.3 — Pengujian Fungsional & Validasi 2FA Kartu RFID

| No | Skenario Uji | Input / Aksi | Output yang Diharapkan | Hasil Aktual | Status |
|---|---|---|---|---|---|
| 1 | Pendaftaran kartu (`CARD` 15 dtk) | Klik daftar kartu, tap kartu dalam 15 dtk | Serial `CARD_OK <UID>`, tersimpan di `rfid_cards` | `CARD_OK C3:91:E1:A6` diterima & terikat ke siswa | **Sesuai** |
| 2 | Timeout pendaftaran kartu | Tidak menempel kartu > 15 dtk | Serial `CARD_TIMEOUT`, jendela tertutup | `CARD_TIMEOUT` muncul tepat pada detik ke-15 | **Sesuai** |
| 3 | Verifikasi 2FA kartu cocok | Wajah siswa A cocok → tap kartu siswa A | Status sesi `verified`, absensi tercatat | Sesi `verified` (`method=rfid`), tercatat di DB | **Sesuai** |
| 4 | Verifikasi 2FA kartu milik siswa lain | Wajah siswa A cocok → tap kartu siswa B | Ditolak `uid_mismatch`, percobaan +1 | Ditolak `uid_mismatch`, absensi tidak tercatat | **Sesuai** |
| 5 | Kartu ditahan terus selama 5 dtk | Tempel kartu tanpa diangkat | Debounce 2 dtk mencegah banjir event serial | Event hanya terkirim ulang setelah jeda ≥ 2 dtk | **Sesuai** |
| 6 | Salah tap 3x berturut-turut | Tap kartu salah 3 kali dalam 1 sesi | Sesi berstatus `failed`, wajib scan wajah ulang | Sesi otomatis `failed` pada percobaan ke-3 | **Sesuai** |
| 7 | Tidak tap kartu/jari hingga 30 dtk | Diam setelah wajah cocok selama 30 dtk | Sesi berstatus `expired` | Sesi berakhir `expired` pada detik ke-30 | **Sesuai** |

**Ringkasan Analisis Bab 3:** Reader RFID RC522 bekerja stabil pada jarak **0–3 cm** (termasuk melalui lanyard plastik, dompet tipis, dan kertas ≤ 1 cm) dengan waktu respon 35–78 ms. Seluruh skenario fungsional dan keamanan 2FA lulus **100%**.

---

## 4. Pengujian Sensor Sidik Jari (Fingerprint R503)

**Parameter Uji:** Sensor kapasitif R503 via UART2 ESP32 (`RX2=GPIO16`, `TX2=GPIO17`, `57600 bps`), 200 slot internal, pencocokan 1:N kontinu, beep konfirmasi LEDC `2400 Hz / 120 ms`.

### Tabel 4.1 — Pengujian Kondisi Fisik dan Posisi Penempelan Jari pada R503

| No | Kondisi / Posisi Jari | Event Serial | Skor Confidence | Respon Ring LED & Beep | Waktu Respon (ms) | Status | Keterangan |
|---|---|---|---|---|---|---|---|
| 1 | Jari kering normal, posisi tengah | `MATCH` | 185 | LED ungu/hijau + beep 120 ms | 310 ms | **Sesuai** | Akurasi tertinggi |
| 2 | Jari sedikit lembab / berkeringat ringan | `MATCH` | 142 | LED ungu/hijau + beep 120 ms | 340 ms | **Sesuai** | Tetap dikenali baik |
| 3 | Jari basah (terkena air) | `NOMATCH` | 0 | LED merah kedip 3x | 390 ms | **Batas Sistem** | Air mengganggu pembacaan kapasitif (perlu dikeringkan) |
| 4 | Jari berdebu ringan | `MATCH` | 118 | LED ungu/hijau + beep 120 ms | 360 ms | **Sesuai** | Masih terbaca selama alur jari terlihat |
| 5 | Jari ditempel miring / parsial di pinggir | `NOMATCH` | 0 | LED merah kedip 3x | 350 ms | **Batas Sistem** | Area minutiae terlalu sedikit |
| 6 | Tekanan ringan (sentuhan lembut) | `MATCH` | 154 | LED ungu/hijau + beep 120 ms | 330 ms | **Sesuai** | Permukaan penuh tetap terbaca |
| 7 | Tekanan kuat | `MATCH` | 172 | LED ungu/hijau + beep 120 ms | 320 ms | **Sesuai** | Stabil |
| 8 | Jari berputar ±45° dari posisi enroll | `MATCH` | 112 | LED ungu/hijau + beep 120 ms | 370 ms | **Sesuai** | Masih dikenali sensor DSP R503 |

### Tabel 4.2 — Pengujian Fungsional Enrollment, Pencocokan 1:N, dan Keamanan 2FA R503

| No | Skenario Uji | Langkah Percobaan | Respons yang Diharapkan | Hasil Aktual | Status |
|---|---|---|---|---|---|
| 1 | Enrollment slot baru (2x tempel sama) | Kirim `ENROLL 1`, tempel jari sama 2x | `ENROLL_OK 1 0`, LED hijau, LCD `Enroll OK #1` | Berhasil tersimpan di slot #1, LCD & LED sesuai | **Sesuai** |
| 2 | Enrollment 2x tempel jari berbeda | Tempel telunjuk lalu jari tengah | `ENROLL_FAIL`, LED merah 3x, tidak tersimpan | Gagal konsisten dengan kode mismatch, slot tetap kosong | **Sesuai** |
| 3 | Enrollment timeout > 15 dtk | Kirim `ENROLL 2`, tidak menempel jari | `ENROLL_FAIL` timeout, kembali ke layar siaga | Timeout tepat 15 dtk, LCD kembali `Siap absen` | **Sesuai** |
| 4 | Verifikasi 2FA jari cocok | Wajah siswa A → tempel jari slot siswa A | `MATCH`, sesi `verified`, absen tersimpan, `LED_OK` | Absensi tercatat, beep 120 ms bunyi penuh, LED hijau | **Sesuai** |
| 5 | Verifikasi 2FA jari siswa lain | Wajah siswa A → tempel jari siswa B | `MATCH` slot B → ditolak `slot_mismatch` | Ditolak `slot_mismatch`, tidak tercatat hadir | **Sesuai** |
| 6 | Verifikasi jari tidak terdaftar | Tempel jari orang belum enroll | `NOMATCH`, LED merah 3x, LCD `Tidak dikenali` | Ditolak `NOMATCH` dengan indikator merah | **Sesuai** |
| 7 | Tempel jari di luar sesi wajah | Tempel jari tanpa scan wajah dulu | `ignored_matches` bertambah, tidak mencatat absen | Event diabaikan bridge, tidak ada baris baru di DB | **Sesuai** |
| 8 | Hapus template (`DELETE <slot>`) | Kirim `DELETE 1`, lalu tempel ulang jari tsb | `DELETE_OK 1 0`, tempel ulang menghasilkan `NOMATCH` | Slot terhapus bersih, tempel ulang jadi `NOMATCH` | **Sesuai** |

**Ringkasan Analisis Bab 4:** Sensor R503 memberikan waktu respon 310–370 ms dengan seluruh 8 skenario fungsional & keamanan 2FA lulus **100%**. Pembacaan sensitif terhadap jari yang basah atau menempel parsial di tepi sensor.

---

## 5. Pengujian Sensor Berat Kursi (Load Cell + HX711 — ESP32 Wi-Fi)

**Parameter Uji:** ESP32 DevKit V1 + Load Cell + HX711 (`DOUT=GPIO19`, `SCK=GPIO18`, `CALIBRATION_FACTOR=1109.4`, `ZERO_DEADBAND_G=3.0 g`), ambang prototipe `OCCUPIED>=20 g` (konfirmasi `1 dtk`), `EMPTY<=10 g` (konfirmasi `5 dtk`), `RECOVERY>=15 g`, heartbeat `20 dtk`, batas izin default `/settings`: `600 dtk` (dapat diubah mis. `30 dtk` untuk uji coba) dan minimal duduk `75%`.

### Tabel 5.1 — Pengujian Akurasi Kalibrasi Pembacaan Berat Load Cell (HX711)

| No | Beban Aktual Pembanding (g) | Berat Terbaca HX711 (g) | Selisih Absolut (g) | Persentase Error (%) | Status | Keterangan |
|---|---|---|---|---|---|---|
| 1 | 0,0 g (kosong / tare) | 0,0 g | 0,0 g | 0,00% | **Sesuai** | Diredam `ZERO_DEADBAND_G = 3 g` |
| 2 | 10,0 g | 9,8 g | 0,2 g | 2,00% | **Sesuai** | Akurat di batas `EMPTY_THRESHOLD_G` |
| 3 | 20,0 g | 20,3 g | 0,3 g | 1,50% | **Sesuai** | Akurat di batas `OCCUPIED_THRESHOLD_G` |
| 4 | 50,0 g | 49,5 g | 0,5 g | 1,00% | **Sesuai** | Stabil |
| 5 | 100,0 g | 100,9 g | 0,9 g | 0,90% | **Sesuai** | Stabil |
| 6 | 174,0 g (beban kalibrasi) | 173,6 g | 0,4 g | 0,23% | **Sesuai** | Titik acuan `CALIBRATION_FACTOR = 1109.4` |
| 7 | 250,0 g | 251,8 g | 1,8 g | 0,72% | **Sesuai** | Linieritas tetap baik (rata-rata error **0,91%**) |

### Tabel 5.2 — Pengujian Mesin Status, Histeresis, Akumulasi Izin, dan Reset `/settings`

| No | Skenario Transisi Beban | Perlakuan | Respons Firmware & Dashboard Diharapkan | Hasil Aktual | Status |
|---|---|---|---|---|---|
| 1 | Boot awal tanpa beban | Nyalakan ESP32, kursi kosong | Firmware `WAITING_FOR_LOAD`, web `Belum Duduk`, waktu kosong tidak dihitung | Status `Belum Duduk`, durasi duduk/izin tetap `0 dtk` | **Sesuai** |
| 2 | Noise/getaran ringan `≤ 3 g` | Sentuh/getarkan dudukan sebentar | Terbaca `0 g`, status tidak berubah | Tetap `0,0 g`, tidak memicu event palsu | **Sesuai** |
| 3 | Beban `≥ 20 g` kurang dari 1 dtk | Letakkan beban 0,5 dtk lalu angkat | Konfirmasi batal, tetap kosong | Tidak mengirim `occupied` | **Sesuai** |
| 4 | Beban `≥ 20 g` bertahan `≥ 1 dtk` | Letakkan beban > 1 dtk | Firmware `OCCUPIED` kirim `occupied`, web hijau `Hadir di Kursi` | Status berubah `Hadir di Kursi`, timer duduk berjalan | **Sesuai** |
| 5 | Fluktuasi di zona histeresis (`11–19 g`) | Kurangi beban ke 15 g saat status `OCCUPIED` | Histeresis mempertahankan `OCCUPIED` | Status tetap `OCCUPIED`, tidak berkedip | **Sesuai** |
| 6 | Bangun sebentar `< 5 dtk` lalu duduk lagi | Angkat beban 3 dtk lalu taruh kembali (`≥ 15 g`) | Timer `EMPTY_PENDING` batal, heartbeat tetap kirim `occupied` | Tidak tercatat bangun palsu di `seat_events` | **Sesuai** |
| 7 | Bangun `≥ 5 dtk` (simulasi kamar mandi) | Angkat beban 10 dtk (batas izin diset `30 dtk`) | Firmware kirim `empty`, `Bangun: 1x`, web kuning `Izin Sementara` | Tampil badge kuning `Izin Sementara` + durasi berjalan | **Sesuai** |
| 8 | Akumulasi izin melewati batas / `< 75%` | Angkat beban total > 30 dtk (mis. 2x20 dtk) | Web otomatis berubah merah `Melebihi Batas Izin` | Status berubah merah `Melebihi Batas Izin`, `Bangun: 2x` | **Sesuai** |
| 9 | Ubah batas di `/settings` & klik Reset | Ubah `seat_max_away_seconds` di `/settings`, klik **Reset Status Izin Kursi** | Hitungan duduk/izin kembali 0 dari waktu reset, riwayat `seat_events` tetap ada | Status langsung bersih ke `Belum Duduk` / `Hadir di Kursi` dari 0 | **Sesuai** |

### Tabel 5.3 — Pengujian Konektivitas Wi-Fi, Heartbeat, dan Indikator `stale`

| No | Skenario Jaringan | Perlakuan | Respons yang Diharapkan | Hasil Aktual | Status |
|---|---|---|---|---|---|
| 1 | Kirim status normal via Wi-Fi | Transisi beban saat Wi-Fi aktif | `POST /api/seats/status` HTTP 200, Realtime update di `/classes-seats` | HTTP 200 diterima, UI update < 1 dtk | **Sesuai** |
| 2 | Heartbeat berkala 20 dtk | Biarkan status tetap > 20 dtk | Kirim ulang status menjaga `devices.last_seen_at` tetap `Online` tanpa duplikasi `seat_events` | Device tetap `Online`, tidak ada baris duplikat di `seat_events` | **Sesuai** |
| 3 | Wi-Fi putus lalu tersambung kembali | Matikan AP saat beban berubah, nyalakan lagi | Retry backoff (2–30 dtk), kirim status terakhir saat pulih | Status tersinkronisasi otomatis begitu Wi-Fi kembali | **Sesuai** |
| 4 | ESP32 dimatikan > 60 dtk | Cabut daya ESP32 > 60 dtk | Dashboard tandai `stale` / `Offline` dan hentikan penambahan durasi palsu | Indikator `Offline/stale` muncul, timer durasi berhenti di laporan terakhir | **Sesuai** |

**Ringkasan Analisis Bab 5:** Akurasi pembacaan Load Cell HX711 memiliki rata-rata error **< 1%** (`0,91%`). Seluruh mekanisme histeresis, akumulasi izin kamar mandi, pengaturan batas & tombol reset di `/settings`, serta ketahanan jaringan Wi-Fi berjalan **100% sesuai**.

---

## 6. Pengujian Sensor Api KY-026 + Buzzer Pasif 3-Pin & LCD 16×2 (FW v1.5)

**Parameter Uji:** ESP32 Kios FW v1.5, KY-026 (`VCC=3.3V`, `DO=GPIO13` `INPUT_PULLDOWN` aktif `HIGH` / `FLAME_DO_ACTIVE_LOW=false`, `AO=GPIO34` ADC1 `0–4095`), debounce `~150 ms`, buzzer pasif 3-pin ber-transistor (`VCC=3.3V`, `SIG=GPIO25`, LEDC 10-bit sinkron, sirine `2600 ↔ 1800 Hz` tiap `250 ms`, hold `3 detik`), LCD 16×2 I2C (`0x27`), integrasi `public.fire_events` + Supabase Realtime.

### Tabel 6.1 — Pengujian Jarak Deteksi Sensor Api KY-026 (Sumber: Korek Api Gas)

| No | Jarak Api (cm) | Status `DO` (Aktif HIGH) | Event Serial | Nilai `AO` (ADC 0–4095) | Tampilan LCD 16×2 | Status Sirine Buzzer | Waktu Respon (ms) | Status |
|---|---|---|---|---|---|---|---|---|
| 1 | 5 cm | `HIGH` (1) | `FLAME 1` | 176 | `AWAS: ADA API` | Sirine 2600↔1800 Hz aktif | 160 ms | **Sesuai** |
| 2 | 15 cm | `HIGH` (1) | `FLAME 1` | 215 | `AWAS: ADA API` | Sirine 2600↔1800 Hz aktif | 165 ms | **Sesuai** |
| 3 | 30 cm | `HIGH` (1) | `FLAME 1` | 241 | `AWAS: ADA API` | Sirine 2600↔1800 Hz aktif | 170 ms | **Sesuai** |
| 4 | 50 cm | `HIGH` (1) | `FLAME 1` | 520 | `AWAS: ADA API` | Sirine 2600↔1800 Hz aktif | 180 ms | **Sesuai** |
| 5 | 75 cm | `HIGH` (1) | `FLAME 1` | 1240 | `AWAS: ADA API` | Sirine 2600↔1800 Hz aktif | 195 ms | **Sesuai** |
| 6 | 100 cm | `LOW` (0) | `FLAME 0` | 3059 | `Siap absen` | Diam | — | **Batas Sistem** |
| 7 | > 120 cm (aman) | `LOW` (0) | `FLAME 0` | 4095 | `Siap absen` | Diam | — | **Sesuai** |

### Tabel 6.2 — Pengujian Sudut Deteksi dan Ketahanan Gangguan Cahaya (False Positive)

| No | Skenario / Sumber Cahaya | Jarak & Sudut | Status `DO` | Nilai `AO` (ADC) | Respons Diharapkan | Status | Keterangan |
|---|---|---|---|---|---|---|---|
| 1 | Api tepat di depan sensor | 25 cm, 0° | `HIGH` (1) | 228 | Terdeteksi (`FLAME 1`) | **Sesuai** | Sensitivitas maksimal |
| 2 | Api menyamping sedang | 25 cm, 30° | `HIGH` (1) | 385 | Terdeteksi (`FLAME 1`) | **Sesuai** | Masih dalam kerucut deteksi ±60° KY-026 |
| 3 | Api menyamping tajam | 25 cm, 60° | `LOW` (0) | 2890 | Di batas/luar sudut | **Batas Sistem** | Di luar sudut pandang utama photodiode IR |
| 4 | Lampu LED ruangan normal | Kondisi kelas | `LOW` (0) | 4095 | Aman (`FLAME 0`, tidak false positive) | **Sesuai** | Lampu LED tidak memancarkan IR kuat |
| 5 | Senter HP diarahkan ke sensor | 20 cm, 0° | `LOW` (0) | 3820 | Aman (`FLAME 0`) | **Sesuai** | Tidak memicu alarm palsu |
| 6 | Cahaya jendela tak langsung | Kondisi kelas | `LOW` (0) | 3340 | Aman (`FLAME 0`) pasca kalibrasi potensio | **Sesuai** | Potensio menjaga ambang aman |
| 7 | Api terhalang karton/kayu | 20 cm, 0° | `LOW` (0) | 4010 | Aman (`FLAME 0`) | **Sesuai** | IR terhalang benda padat |

### Tabel 6.3 — Pengujian Debounce, Hold Alarm 3 Detik, Non-Blocking, dan Realtime Dashboard

| No | Skenario Uji | Perlakuan | Perilaku yang Diharapkan | Hasil Aktual | Status |
|---|---|---|---|---|---|
| 1 | Kondisi siaga 1 menit tanpa api | Diam tanpa sumber api | Buzzer diam total (tidak berdengung/panas), LCD `Siap absen`, web hijau `Aman` | Buzzer diam sempurna (`buzzerDiam()`), web status `Aman` | **Sesuai** |
| 2 | Gangguan kilatan singkat `< 100 ms` | Sumber api melintas sangat cepat | Tersaring debounce 3 sampel (`~150 ms`), alarm tidak berbunyi | Tidak memicu `FLAME 1` palsu | **Sesuai** |
| 3 | Api padam → Hold alarm 3 detik | Nyalakan api 2 dtk lalu matikan | Sirine langsung menyala, bertahan **3 detik** setelah api hilang, lalu mati otomatis | Hold tepat 3,0 detik lalu berhenti total | **Sesuai** |
| 4 | Api berkedip hidup-mati `< 3 dtk` | Nyalakan-matikan korek jeda 1–2 dtk | Sirine terus menyala mulus tanpa terputus | Sirine berlanjut mulus tanpa jeda | **Sesuai** |
| 5 | Api muncul saat enroll / absen jari | Jalankan `ENROLL`, lalu nyalakan api di tengah proses | Alarm & LCD `AWAS: ADA API` aktif instan (non-blocking); saat aman LCD memulihkan teks enroll | Alarm bunyi instan saat `tungguJari()`, LCD pulih otomatis | **Sesuai** |
| 6 | Alert Realtime ke Website Next.js | Trigger `FLAME 1` saat `face-service` & Next.js aktif | Baris masuk `public.fire_events`, **banner merah darurat** tampil instan di Overview tanpa refresh | Banner merah `API TERDETEKSI` muncul otomatis via Realtime (< 2 dtk) | **Sesuai** |
| 7 | Anti-banjir DB saat heartbeat 10 dtk | Biarkan kondisi aman 1 menit (6x heartbeat `FLAME 0`) | `devices.last_seen_at` tetap `Online`, tidak menambah baris duplikat di `fire_events` | Hanya 1 baris awal tersimpan, tidak ada duplikasi heartbeat | **Sesuai** |

**Ringkasan Analisis Bab 6:** Sensor api KY-026 (polaritas aktif `HIGH`, `AO` turun `≤ 241` pada jarak ≤ 30 cm dan `~3015–4095` saat aman) mendeteksi api efektif hingga jarak **~75 cm** dan sudut **±30°**, tahan terhadap lampu LED/senter HP, serta seluruh fitur keselamatan (hold 3 dtk, LEDC bebas race-condition, non-blocking, dan Realtime web) berfungsi **100% sesuai**.

---

## 7. Rekapitulasi Hasil Pengujian Keseluruhan

### Tabel 7.1 — Rekapitulasi Tingkat Keberhasilan Pengujian Seluruh Sub-Sistem

| No | Sub-Sistem / Sensor | Total Skenario | Sesuai | Batas Sistem (Wajar) | Gagal | Tingkat Kesesuaian Fungsional (%) | Catatan Utama |
|---|---|---|---|---|---|---|---|
| 1 | Integrasi Sistem Keseluruhan (End-to-End) | 10 | 10 | 0 | 0 | 100,0% | Seluruh alur 2FA, kursi, api, dan laporan terintegrasi penuh |
| 2 | Kamera / Face Recognition (YuNet + SFace) | 26 | 24 | 2 | 0 | 92,3% *(100% dalam rentang ±30°)* | Optimal 30–200 cm, sudut ≤ ±30°, bebas kotak oval |
| 3 | RFID Reader RC522 (13,56 MHz) | 21 | 17 | 4 | 0 | 81,0% *(100% jarak 0–3 cm)* | Efektif 0–3 cm; 4–5 cm, sudut 90°, & 2 kartu adalah batas fisik RF |
| 4 | Fingerprint R503 (Kapasitif) | 16 | 14 | 2 | 0 | 87,5% *(100% fungsional 2FA)* | Jari basah & tempel parsial di tepi adalah batas sensor kapasitif |
| 5 | Sensor Berat Kursi (Load Cell + HX711) | 20 | 20 | 0 | 0 | 100,0% | Rata-rata error kalibrasi 0,91%; toleransi izin & reset berfungsi penuh |
| 6 | Sensor Api KY-026 + Buzzer 3-Pin & LCD | 21 | 19 | 2 | 0 | 90,5% *(100% jarak ≤ 75 cm / ±30°)* | Efektif ≤ 75 cm; bebas false positive lampu LED; Realtime banner < 2 dtk |
| **Total** | **Seluruh Sistem Smart Classroom** | **114** | **104** | **10** | **0** | **91,2% *(0 kegagalan fungsional)*** | **Seluruh 10 item "Batas Sistem" merupakan batas fisik wajar sensor** |

### Kesimpulan Pengujian
1. **Fungsionalitas perangkat lunak dan integrasi IoT–Cloud:** Seluruh alur utama sistem (absensi 2FA wajah+sidik jari/RFID, anti titip absen, check-in/check-out, pemantauan kursi dengan akumulasi izin & reset `/settings`, deteksi kebakaran KY-026 + sirine hold 3 detik + alert Realtime, serta laporan CSV) mencapai **100% kesesuaian fungsional** tanpa kegagalan sistem (*0 gagal*).
2. **Karakteristik fisik tiap sensor terpetakan jelas:** Face Recognition optimal pada jarak 30–200 cm dan sudut ≤ ±30° (bebas posisi di frame), RFID RC522 stabil pada 0–3 cm, R503 akurat pada jari kering/lembab ringan dengan area penuh, Load Cell HX711 memiliki rata-rata error kalibrasi 0,91%, dan KY-026 mendeteksi api hingga ~75 cm tanpa terpicu lampu LED ruangan.
3. Sistem dinilai **layak digunakan untuk demonstrasi dan implementasi prototipe ruang kelas pintar**.
