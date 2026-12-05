# Prompt Chat — Pembuatan Dokumen Word Tabel Pengujian Semua Sensor

> Salin seluruh isi blok prompt di bawah ini ke ChatGPT / Claude / Gemini (atau agen dengan dukungan pembuatan `.docx`) untuk menghasilkan dokumen **Microsoft Word (`.docx`) Bab Pengujian Sensor & Integrasi Sistem** yang rapi, formal, dan siap diisi hasil percobaan lapangan / dilampirkan ke laporan Proyek SK / Tugas Akhir.

---

```markdown
Kamu adalah Technical Writer dan Embedded/AIoT Test Engineer senior. Buatkan **dokumen pengujian sistem siap ekspor ke Microsoft Word (`.docx`)** untuk proyek **"Smart Classroom Attendance & Safety Monitoring System"** (Universitas Gunadarma).

## Tujuan & Format Output Microsoft Word
- **Format:** Susun seluruh dokumen dengan struktur laporan pengujian formal berbahasa Indonesia baku, siap dijadikan file `.docx` (Microsoft Word). Jika kamu memiliki kemampuan membuat file `.docx` langsung, hasilkan file `Pengujian_Sensor_Smart_Classroom.docx`; jika tidak, tampilkan tabel Markdown rapi + panduan/skrip `python-docx` opsional.
- **Gaya Laporan Word:**
  - Gunakan penomoran bab dan tabel berurutan (mis. **Tabel 1.1**, **Tabel 2.1**, dst.) dengan judul tabel di atas setiap tabel.
  - Setiap bagian sensor harus memuat:
    1. **Tujuan Pengujian** (1 paragraf singkat)
    2. **Alat, Parameter & Kondisi Uji** (bullet singkat sesuai spesifikasi di bawah)
    3. **Tabel Skenario Pengujian** (kolom hasil pengukuran diisi placeholder `[Isi hasil]` / `[Berhasil / Gagal]` agar siap diisi saat praktikum/uji lapangan)
    4. **Template Ringkasan Analisis & Tingkat Keberhasilan (%)** di bawah tabel (rumus: `Jumlah Berhasil / Total Percobaan × 100%` + ruang `[Isi analisis]`).
  - Sertakan juga placeholder dokumentasi foto uji: `[Lampiran Foto X: Deskripsi pengujian]`.

---

## SPESIFIKASI AKTUAL SISTEM (JADIKAN ACUAN PARAMETER PENGUJIAN)

1. **Kamera / Face Recognition (PC Kelas Lokal):**
   - Webcam USB (720p/1080p) + FastAPI lokal (`port 8000`) dengan OpenCV **YuNet** (`DET_WIDTH = 320`, `score_threshold = 0.70`) dan **SFace** Multi-Template Embedding hingga 10 pose per siswa (`(K, 128)` di `embeddings_yunet.npz`).
   - Ambang kecocokan: `THRESHOLD = 0.37` (cosine similarity), `MARGIN = 0.08` (selisih peringkat 1 vs 2).
   - Validasi posisi: bebas kotak oval (menggunakan kotak deteksi dinamis `face_box`), syarat wajah utuh di frame (`in_frame`) dan ukuran tinggi wajah minimal `10%` tinggi frame (`MIN_FACE_HEIGHT_RATIO = 0.10`; bila terlalu kecil → `face_too_small`, terpotong tepi → `partial_face`).

2. **RFID Reader RC522 (ESP32 Kios via USB Serial 115200 bps):**
   - Frekuensi 13,56 MHz (kartu MIFARE, UID 4-byte format `AA:BB:CC:DD`), bus SPI (`SS=GPIO5`, `RST=GPIO27`, `SCK=18`, `MISO=19`, `MOSI=23`).
   - Jendela pendaftaran kartu `CARD` 15 detik, debounce pembacaan kartu berulang 2 detik, batas salah 2FA 3 percobaan (`MAX_ATTEMPTS = 3`), TTL sesi 2FA 30 detik.

3. **Sensor Sidik Jari R503 (ESP32 Kios via UART2 57600 bps):**
   - Sensor kapasitif 200 slot template internal, UART2 (`RX2=GPIO16`, `TX2=GPIO17`, `WAKEUP=GPIO4`), cincin LED RGB (Biru = siaga, Ungu/Hijau = cocok, Merah 3x = gagal), beep konfirmasi LEDC `2400 Hz` selama `120 ms`.
   - Pencocokan 1:N kontinu di firmware (`MATCH <slot> <confidence>` / `NOMATCH`), enroll 2x tempel jari dengan timeout `15 detik` per tahap.

4. **Sensor Berat Kursi — Load Cell + Modul HX711 (ESP32 Wi-Fi):**
   - Pin `DOUT=GPIO19`, `SCK=GPIO18`, kirim `POST /api/seats/status` via Wi-Fi ke Next.js → Supabase (`seat_status` + `seat_events` + Realtime).
   - Parameter firmware prototipe: `CALIBRATION_FACTOR = 1109.4`, `ZERO_DEADBAND_G = 3.0 g`, histeresis `OCCUPIED_THRESHOLD_G >= 20 g` (konfirmasi `1 detik`), `EMPTY_THRESHOLD_G <= 10 g` (delay `5 detik` sebelum `ABSENT`/`empty`), `RECOVERY_THRESHOLD_G >= 15 g` (batal kosong), heartbeat `20 detik`, indikator `stale` dashboard `60 detik`. *(Sertakan catatan: untuk pengujian skala kursi manusia sesungguhnya, ambang dapat disesuaikan misalnya `occupied >= 15 kg`, `empty <= 10 kg`.)*

5. **Sensor Api KY-026 + Buzzer Pasif 3-Pin & LCD I2C 16×2 (ESP32 Kios FW v1.5):**
   - KY-026: `VCC = 3.3V`, `DO = GPIO13` (aktif `LOW`, `INPUT_PULLUP`), `AO = GPIO34` (ADC1 12-bit `0–4095`, `ADC_11db`), debounce 3 sampel berbasis `millis()` (~`150 ms`), kirim `FLAME <0|1> <adc>` + heartbeat `10 detik`.
   - Buzzer pasif 3-pin ber-transistor: `VCC = 3.3V`, `SIG = GPIO25`, driver LEDC sinkron 10-bit, sirine `2600 Hz ↔ 1800 Hz` tiap `250 ms` dengan **hold 3 detik** setelah api padam (`BUZZER_HOLD_MS = 3000 ms`), prioritas menang atas beep absensi, tetap responsif saat proses enroll/verifikasi (non-blocking).
   - LCD 16×2 I2C (`SDA=21`, `SCL=22`): menampilkan `AWAS: ADA API / Cek kelas!` saat api aktif dan memulihkan layar sebelumnya saat aman.
   - Integrasi Website: `face-service` meneruskan perubahan status ke `POST /api/fire/events` → `public.fire_events` (Supabase) → **Supabase Realtime** memunculkan banner darurat merah & badge `API TERDETEKSI` di dashboard Next.js tanpa refresh.

---

## DAFTAR TABEL SKENARIO PENGUJIAN YANG WAJIB DIBUAT

Buat seluruh tabel berikut secara lengkap, rapi, dan konsisten:

### BAB 1 — PENGUJIAN SENSOR KAMERA (FACE RECOGNITION — YuNet + SFace)

#### Tabel 1.1 — Pengujian Pengaruh Jarak Kamera terhadap Deteksi dan Pengenalan Wajah
Kolom: `No | Jarak Kamera (cm) | Status Deteksi (Terdeteksi / partial / face_too_small / Tidak) | Nilai Skor Cosine (0–1) | Hasil Pengenalan (Benar / Salah / Ditolak) | Waktu Respon (ms) | Keterangan`
Skenario baris wajib:
1. 30 cm (sangat dekat)
2. 50 cm (jarak ideal kios)
3. 75 cm (jarak normal)
4. 100 cm (1 meter)
5. 150 cm (1,5 meter)
6. 200 cm (2 meter)
7. 250 cm (uji batas `face_too_small`)

#### Tabel 1.2 — Pengujian Pengaruh Sudut / Orientasi Wajah (Angle)
Kolom: `No | Sudut / Pose Wajah | Status Deteksi | Skor Cosine Tertinggi | Hasil Kecocokan (Threshold ≥ 0,37) | Status (Lulus / Gagal) | Keterangan`
Skenario baris wajib:
1. Lurus menghadap kamera (0°)
2. Menoleh kiri ±15°
3. Menoleh kiri ±30°
4. Menoleh kiri ±45°
5. Menoleh kanan ±15°
6. Menoleh kanan ±30°
7. Menoleh kanan ±45°
8. Menunduk ±20°
9. Mendongak ±20°
10. Miring kepala (roll) ±15°

#### Tabel 1.3 — Pengujian Posisi di Frame, Pencahayaan, dan Kondisi Khusus
Kolom: `No | Skenario Uji | Kondisi / Perlakuan | Respons Sistem yang Diharapkan | Skor Cosine / Reason | Status (Lulus / Gagal) | Keterangan`
Skenario baris wajib:
1. Wajah di tengah frame
2. Wajah bergeser ke kiri / bawah frame (bebas kotak oval)
3. Wajah terpotong tepi frame
4. Pencahayaan ruang kelas terang (lampu penuh)
5. Pencahayaan sedang / normal
6. Pencahayaan redup / backlight (membelakangi jendela)
7. Subjek memakai kacamata
8. Subjek memakai masker (menutup hidung & mulut)
9. Wajah asing / tidak terdaftar di `.npz` (uji False Accept → harus ditolak `below_threshold`)
10. Dua orang berdiri bersamaan di depan kamera (sistem memilih wajah terbesar)

---

### BAB 2 — PENGUJIAN SENSOR RFID (RC522 — 13,56 MHz)

#### Tabel 2.1 — Pengujian Jarak Baca Kartu RFID terhadap Reader RC522
Kolom: `No | Jarak Kartu ke Sensor (cm) | Status Pembacaan (Terbaca / Tidak) | UID Terbaca | Waktu Respon (ms) | Jumlah Berhasil (dari 5x Uji) | Keterangan`
Skenario baris wajib:
1. 0 cm (menempel langsung di permukaan reader)
2. 1 cm
3. 2 cm
4. 3 cm
5. 4 cm
6. 5 cm

#### Tabel 2.2 — Pengujian Media Penghalang dan Posisi Penempelan Kartu
Kolom: `No | Kondisi / Media Penghalang | Status Pembacaan | UID Terbaca | Waktu Respon (ms) | Status (Lulus / Gagal) | Keterangan`
Skenario baris wajib:
1. Tanpa penghalang, posisi kartu sejajar (0°)
2. Posisi kartu miring (±45°)
3. Posisi kartu tegak lurus (90°)
4. Di dalam tempat ID card plastik / lanyard
5. Di dalam dompet kulit/kain (±3 mm)
6. Terhalang buku/kertas tebal (±1 cm)
7. Terhalang pelat logam / bodi belakang ponsel
8. Dua kartu RFID ditempel bersamaan (uji tabrakan / anti-collision)

#### Tabel 2.3 — Pengujian Fungsional & Validasi 2FA Kartu RFID
Kolom: `No | Skenario Uji | Input / Aksi | Output Serial & LCD yang Diharapkan | Status di Dashboard / DB | Status (Lulus / Gagal)`
Skenario baris wajib:
1. Pendaftaran kartu baru (`CARD` window 15 dtk) → kartu ditempel
2. Pendaftaran kartu melewati 15 detik tanpa tempel (`CARD_TIMEOUT`)
3. Tap kartu terdaftar yang sesuai dengan wajah terverifikasi (`verified`)
4. Tap kartu milik siswa lain saat sesi wajah siswa A aktif (`uid_mismatch`)
5. Tap kartu tidak terdaftar di tabel `rfid_cards`
6. Kartu ditahan/ditempel terus-menerus selama 5 detik (uji debounce 2 detik)
7. Salah kartu 3 kali berturut-turut dalam 1 sesi (`failed`)
8. Tidak menempel kartu/jari hingga 30 detik (`expired`)

---

### BAB 3 — PENGUJIAN SENSOR SIDIK JARI (FINGERPRINT R503)

#### Tabel 3.1 — Pengujian Kondisi Fisik Jari dan Posisi Penempelan pada Sensor R503
Kolom: `No | Kondisi / Posisi Jari | Event Serial (`MATCH` / `NOMATCH`) | Skor Confidence R503 | Indikator Ring LED & Beep | Waktu Respon (ms) | Keterangan`
Skenario baris wajib:
1. Jari kering normal, posisi tepat di tengah sensor
2. Jari sedikit lembab / berkeringat ringan
3. Jari basah (terkena air)
4. Jari kotor / berdebu ringan
5. Jari ditempel miring / hanya sebagian permukaan (parsial)
6. Tekanan ringan (sentuhan lembut)
7. Tekanan kuat
8. Jari berputar ±45° dari posisi saat pendaftaran

#### Tabel 3.2 — Pengujian Fungsional Enrollment, Pencocokan 1:N, dan Keamanan 2FA R503
Kolom: `No | Skenario Uji | Langkah Percobaan | Respons Serial & LCD yang Diharapkan | Hasil Aktual | Status (Lulus / Gagal)`
Skenario baris wajib:
1. Enrollment slot baru (2x tempel jari yang sama → `ENROLL_OK`)
2. Enrollment gagal karena tempelan 1 & 2 jari berbeda (`ENROLL_FAIL`)
3. Enrollment timeout >15 detik tanpa jari ditempel
4. Verifikasi jari terdaftar & cocok dengan kandidat wajah (`MATCH` + `verified` + beep 120 ms + LED hijau)
5. Verifikasi jari terdaftar tetapi milik siswa berbeda (`slot_mismatch` — anti titip absen)
6. Verifikasi jari yang tidak terdaftar (`NOMATCH` + LED merah 3x)
7. Penempelan jari di luar sesi wajah aktif (harus diabaikan, tidak mencatat absensi)
8. Penghapusan template (`DELETE <slot>`) lalu uji tempel ulang (harus `NOMATCH`)

---

### BAB 4 — PENGUJIAN SENSOR BERAT KURSI (LOAD CELL + HX711)

#### Tabel 4.1 — Pengujian Akurasi Kalibrasi Pembacaan Berat Load Cell (HX711)
Kolom: `No | Beban Aktual Pembanding (g / kg) | Berat Terbaca HX711 (g / kg) | Selisih / Error Absolut | Persentase Error (%) | Keterangan`
*(Sertakan rumus: `Error (%) = |Berat Aktual - Berat Terbaca| / Berat Aktual × 100%`)*
Skenario baris wajib:
1. 0 g (tanpa beban / pasca tare)
2. 10 g (atau beban kecil sesuai skala prototipe/kursi)
3. 20 g (tepat di ambang `OCCUPIED_THRESHOLD_G`)
4. 50 g
5. 100 g
6. 174 g (beban referensi kalibrasi awal `CALIBRATION_FACTOR = 1109.4`)
7. 250 g / 500 g *(atau beban duduk aktual bila diuji pada kursi penuh)*

#### Tabel 4.2 — Pengujian Mesin Status, Deadband, dan Histeresis Okupansi Kursi
Kolom: `No | Skenario Transisi Beban | Berat & Durasi | Status Firmware yang Diharapkan | Status di Dashboard (`/classes-seats`) | Status (Lulus / Gagal)`
Skenario baris wajib:
1. Kondisi awal setelah ESP32 menyala (tanpa beban) → `WAITING_FOR_LOAD` (`unknown`)
2. Gangguan/getaran kecil `≤ 3 g` (`ZERO_DEADBAND_G`) → terbaca `0 g`, status tidak berubah
3. Beban `≥ 20 g` ditempatkan sebentar `< 1 detik` lalu diangkat → tidak berubah jadi `occupied`
4. Beban `≥ 20 g` bertahan `≥ 1 detik` → berubah ke `OCCUPIED` (`occupied`)
5. Beban berfluktuasi di zona histeresis (`11–19 g`) saat status `OCCUPIED` → tetap `OCCUPIED`
6. Beban turun `≤ 10 g` selama `3 detik` lalu naik kembali `≥ 15 g` (`RECOVERY_THRESHOLD_G`) → timer batal, tetap `OCCUPIED`
7. Beban turun `≤ 10 g` bertahan `≥ 5 detik` (`ABSENCE_DELAY_MS`) → berubah ke `ABSENT` (`empty`)

#### Tabel 4.3 — Pengujian Konektivitas Wi-Fi, Heartbeat, dan Ketahanan Jaringan Kursi
Kolom: `No | Skenario Jaringan | Perlakuan | Respons yang Diharapkan | Hasil Aktual | Status (Lulus / Gagal)`
Skenario baris wajib:
1. Pengiriman normal saat status berubah (`POST /api/seats/status` → HTTP 200 + update Realtime)
2. Tidak ada perubahan beban selama >20 detik (uji heartbeat 20 dtk menjaga `devices.last_seen_at` tetap `Online`)
3. Wi-Fi / server mati saat beban berubah, lalu dinyalakan kembali (uji retry backoff & kirim status terakhir `dirty`)
4. ESP32 dimatikan >60 detik (uji indikator `stale` / `Offline` di dashboard)

---

### BAB 5 — PENGUJIAN SENSOR API (KY-026) + BUZZER PASIF 3-PIN & ALERT REALTIME

#### Tabel 5.1 — Pengujian Jarak Deteksi Sensor Api KY-026 (Sumber Api: Korek Api / Lilin)
Kolom: `No | Jarak Sumber Api (cm) | Status Pin DO (`LOW`=Api / `HIGH`=Aman) | Nilai Analog AO (ADC 0–4095) | Tampilan LCD 16×2 | Status Sirine Buzzer | Waktu Respon (ms) | Keterangan`
Skenario baris wajib:
1. 5 cm
2. 15 cm
3. 30 cm
4. 50 cm
5. 75 cm
6. 100 cm
7. >120 cm (di luar jangkauan sensitivitas potensio)

#### Tabel 5.2 — Pengujian Sudut Deteksi dan Ketahanan Gangguan Cahaya (False Positive)
Kolom: `No | Skenario / Sumber Cahaya | Jarak & Sudut | Status DO (`0`/`1`) | Nilai ADC | Hasil yang Diharapkan | Status (Lulus / Gagal)`
Skenario baris wajib:
1. Api tepat di depan sensor (sudut 0°, jarak 25 cm) → Terdeteksi (`1`)
2. Api pada sudut 30° (jarak 25 cm) → Terdeteksi / catat batas sudut
3. Api pada sudut 60° (jarak 25 cm) → Catat batas sudut deteksi
4. Cahaya lampu LED ruangan normal (tanpa api) → Aman (`0`, tidak false positive)
5. Cahaya senter HP diarahkan ke sensor (jarak 20 cm) → Aman (`0`)
6. Cahaya matahari tidak langsung dari jendela → Aman (`0`, sesudah kalibrasi potensio)
7. Sumber api terhalang penghalang tidak tembus IR (karton/kayu) → Aman (`0`)

#### Tabel 5.3 — Pengujian Logika Debounce, Hold Alarm 3 Detik, Non-Blocking, dan Realtime Website
Kolom: `No | Skenario Uji | Perlakuan | Perilaku Buzzer, LCD & Website yang Diharapkan | Hasil Aktual | Status (Lulus / Gagal)`
Skenario baris wajib:
1. Kondisi siaga normal (tanpa api) selama 1 menit → Buzzer diam total (tidak berdengung/hangat), LCD `Siap absen`, web status hijau `Aman`
2. Kilatan gangguan sangat singkat (<100 ms) → Tersaring debounce (~150 ms), alarm tidak berbunyi
3. Api terdeteksi lalu dijauhkan → Sirine `2600 ↔ 1800 Hz` langsung menyala, bertahan **hold 3 detik** setelah api hilang, lalu mati total
4. Api berkedip hidup-mati berulang dalam rentang <3 detik → Sirine terus menyala mulus tanpa terputus
5. Api muncul di tengah proses pendaftaran/verifikasi jari R503 → Alarm & LCD `AWAS: ADA API` tetap aktif instan (non-blocking), dan teks LCD sebelumnya pulih saat api padam
6. Integrasi Realtime ke website Next.js → Begitu `FLAME 1` terjadi, baris masuk `public.fire_events` dan **banner merah darurat** muncul otomatis di Overview tanpa refresh (<2 dtk)
7. Stabilitas database saat tidak ada perubahan selama 1 menit → Heartbeat `FLAME 0` tiap 10 dtk menjaga perangkat `Online` tanpa membuat baris duplikat di `fire_events`

---

### BAB 6 — PENGUJIAN INTEGRASI SISTEM END-TO-END

#### Tabel 6.1 — Pengujian Skenario Gabungan Seluruh Sub-Sistem
Kolom: `No | Skenario End-to-End | Langkah Uji | Hasil Diharapkan (Hardware + DB + Website) | Waktu Total (dtk) | Status (Lulus / Gagal)`
Skenario baris wajib:
1. Absen masuk (check-in) 2FA: Wajah + Sidik Jari R503 → tersimpan di `attendance` (`present`/`late`), LED hijau, Realtime update di Overview
2. Absen masuk (check-in) 2FA: Wajah + Kartu RFID RC522 → tersimpan di `attendance`, Realtime update
3. Absen pulang (check-out) setelah jam `checkout_after` → kolom `check_out_at` terisi
4. Uji anti-duplikat / anti-titip absen (wajah siswa A + jari/kartu siswa B) → ditolak, tidak tercatat hadir
5. Operasi bersamaan: siswa duduk di kursi (`occupied`), siswa lain absen 2FA, dan uji alarm api KY-026 → seluruh kanal berjalan paralel tanpa saling mengganggu

---

## PENUTUP DOKUMEN
Tambahkan di akhir dokumen:
- **Tabel Rekapitulasi Tingkat Keberhasilan Seluruh Sensor** (6 baris: Kamera, RFID RC522, Fingerprint R503, Load Cell HX711, Sensor Api KY-026 + Buzzer, dan Integrasi End-to-End; kolom: `Sub-Sistem | Jumlah Skenario | Lulus | Gagal | Persentase (%) | Catatan`).
- **Template Kesimpulan Umum Pengujian** siap lengkapi setelah data lapangan dimasukkan.
```
