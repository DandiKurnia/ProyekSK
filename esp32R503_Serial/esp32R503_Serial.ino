// ==================================================
// ESP32 + R503 Fingerprint - Jembatan USB Serial
// ==================================================
// Protokol baris (Line-based, 115200 baud) lewat kabel USB.
// Serial Monitor Arduino IDE tetap bisa dipakai manual (perintah: e, d, c, m).
//
//   PING             -> "PONG <jumlah_template>"
//   ENROLL <id>      -> "ENROLLING <id>" ... "ENROLL_OK <id>" / "ENROLL_FAIL <id> <kode>"
//   DELETE <id>      -> "DELETE_OK <id>" / "DELETE_FAIL <id> <kode>"
//   CLEAR            -> "CLEAR_OK 0" / "CLEAR_FAIL <kode>"
//   LED_OK           -> "LED_DONE" (kedip hijau, dipakai saat absensi terverifikasi)
//   CARD             -> "CARDWAIT" ... "CARD_OK <UID>" / "CARD_TIMEOUT" (jendela tempel kartu 15 detik)
//   CANCEL           -> membatalkan jendela CARD yang sedang terbuka
//   LCD <b1>|<b2>    -> tampilkan teks bebas (tanpa balasan; mis. "LCD BUDI|Hadir OK")
//
// LCD I2C 16x2 (backpack PCF8574): VCC=5V, GND=GND, SDA=GPIO21, SCL=GPIO22.
// Install di Library Manager: "LiquidCrystal I2C" (Frank de Brabander).
// Alamat umum 0x27; ganti LCD_ADDR 0x3F bila LCD hanya backlight tanpa teks.
//
// KY-026 (sensor api inframerah): VCC=3.3V (WAJIB 3.3V, jangan 5V), GND=GND,
//   DO=GPIO13 (INPUT_PULLDOWN, aktif HIGH = api terdeteksi), AO=GPIO34 (ADC1, input-only).
//   Kepekaan diatur potensio modul; varian modul aktif-LOW: ubah FLAME_DO_ACTIVE_LOW true.
//
// Buzzer pasif 3-pin ber-transistor (VCC / I/O-SIG / GND):
//   VCC  = 3.3V (aman untuk GPIO25, baik transistor NPN maupun PNP)
//   GND  = GND
//   SIG  = GPIO25 (BUZZER_PIN)
//   Nada = PWM LEDC bawaan core ESP32 3.x (ledcAttach/ledcWriteTone/ledcDetach, sinkron).
//   Diam = kanal LEDC dilepas + pin OUTPUT pada level BUZZER_ACTIVE_LOW ? HIGH : LOW.
//
// Event dari ESP32 ke laptop:
//   BOOT <versi>              -> saat ESP32 menyala
//   READY <jumlah_template> [RFID <nama_reader>] -> sensor siap dipakai
//   SENSOR_FAIL 0             -> sensor tidak terdeteksi (cek wiring 3.3V / TX-RX)
//   MATCH <id> <confidence>   -> sidik jari cocok
//   NOMATCH                   -> sidik jari tidak dikenali
//   CARD <UID>                -> kartu RFID ditempel (dipakai bila sesi verifikasi aktif)
//   PLACE <id> / REMOVE       -> instruksi saat proses enroll
//   FLAME <0|1> <adc>         -> status api KY-026 berubah (1 = api terdeteksi)
//   FLAME <0|1> <adc>         -> diulang tiap ~10 dtk sebagai heartbeat
// ==================================================

#include <Adafruit_Fingerprint.h>  // Library protokol paket biner UART sensor sidik jari (R503 / AS608)
#include <SPI.h>                   // Bus SPI untuk reader RFID RC522
#include <MFRC522.h>               // Driver reader RFID RC522 (kartu MIFARE 13.56 MHz)
#include <Wire.h>                  // Bus I2C untuk LCD 16x2 (backpack PCF8574)
#include <LiquidCrystal_I2C.h>     // Driver LCD I2C (library "LiquidCrystal I2C" / Frank de Brabander)

#define FW_VERSION "1.5"           // v1.5: hold alarm api 3 dtk + jeda non-blocking + beep MATCH benar-benar bunyi
// LCD I2C 16x2: SDA=GPIO21, SCL=GPIO22 (default Wire ESP32), VCC=5V, GND=GND.
// Alamat I2C umum 0x27; sebagian modul 0x3F -> ganti bila LCD hanya menyala tanpa teks.
#define LCD_ADDR    0x27           // Alamat I2C modul backpack LCD (ubah 0x3F bila teks tidak muncul)
#define LCD_COLS    16             // Jumlah kolom karakter LCD (dipotong bila teks lebih panjang)
#define LCD_ROWS    2              // Jumlah baris LCD
#define I2C_SDA_PIN 21             // GPIO21 -> SDA (jalur data I2C, default Wire ESP32)
#define I2C_SCL_PIN 22             // GPIO22 -> SCL (jalur clock I2C), VCC LCD ke 5V, GND ke GND

// ---------- Sensor Api KY-026 ----------
// DO=GPIO13 (digital, polaritas ikut FLAME_DO_ACTIVE_LOW), AO=GPIO34 (ADC1, hanya-input). Tidak butuh library.
// GPIO34 sengaja dipakai: pin itu tidak dipakai UART2/SPI/I2C dan hanya bisa jadi input.
#define FLAME_DO_ACTIVE_LOW false  // false = modul aktif HIGH (api -> DO HIGH, AO turun kecil); true = varian aktif LOW (api -> DO LOW)
#define FLAME_DO_PIN  13           // GPIO13 -> DO KY-026 (api bila DO == pola aktif di atas)
#define FLAME_AO_PIN  34           // GPIO34 -> AO KY-026 (0..4095; ada api -> turun kecil, aman -> tinggi)
#define FLAME_REPORT_MS 10000UL    // Heartbeat status tiap 10 dtk walau tidak berubah
#define FLAME_SAMPLE_MS 50UL       // Jarak antar sampel DO (dasar waktu debounce, bukan delay loop)
#define FLAME_DEBOUNCE 3           // Perlu 3 sampel sama berturut-turut (~150 ms) agar status berubah

bool flameApi = false;             // Status api terakhir yang dilaporkan
bool flameMentah = false;          // Bacaan mentah sampel terakhir (untuk debounce)
uint8_t flameHitung = 0;           // Jumlah sampel mentah yang konsisten berturut-turut
uint32_t flameSampelTerakhir = 0;  // millis() sampel DO terakhir (gerbang FLAME_SAMPLE_MS)
uint32_t flameTerakhir = 0;        // millis() laporan terakhir ke laptop
int flameAdc = 0;                  // Nilai AO terakhir (dilaporkan bersama status)

// ---------- Buzzer pasif 3-pin ber-transistor ----------
// Pasif = butuh gelombang PWM; nada dibangkitkan API LEDC bawaan core ESP32 3.x
// (ledcAttach/ledcWriteTone/ledcDetach, sinkron, tanpa library tambahan). tone()/noTone()
// sengaja tidak dipakai: noTone() asinkron di toneTask core 0 -> race dengan pinMode/digitalWrite.
// Wiring: VCC=3.3V, GND=GND, SIG/I/O=GPIO25.
// BUZZER_ACTIVE_LOW false = modul transistor NPN: SIG LOW = diam, HIGH/PWM = bunyi.
// Jika modul 3-pin ber-transistor aktif-LOW (PNP) terasa panas atau berdengung tipis saat diam,
// ubah ke true: saat itu SIG HIGH = diam dan nada tetap dibangkitkan LEDC.
#define BUZZER_PIN       25        // GPIO25 -> SIG/I/O buzzer
#define BUZZER_ACTIVE_LOW false    // true bila modul PNP (panas/berdengung saat diam -> ganti true)
#define BUZZER_ALARM_MS  250UL     // Ganti nada sirine tiap 250 ms
#define BUZZER_OK_MS     120UL     // Durasi bunyi pendek saat absensi terverifikasi
#define BUZZER_HOLD_MS   3000UL    // Sirine tetap berbunyi 3 dtk setelah api hilang (anti putus-putus)

bool buzzerNadaTinggi = false;     // Sirine: bergantian nada rendah/tinggi
bool buzzerSirineAktif = false;    // true = sirine sedang berjalan (untuk nada pertama instan)
uint32_t buzzerGanti = 0;          // millis() pergantian nada sirine terakhir
bool buzzerBeepAktif = false;      // true = beep absensi masih harus berbunyi (flag, bukan sentinel 0 -> aman rollover)
uint32_t buzzerBeep = 0;           // millis() deadline bunyi pendek absensi
uint32_t buzzerHoldSampai = 0;     // millis() batas akhir sirine ditahan setelah api hilang
bool buzzerHoldAktif = false;      // true = sirine sedang ditahan setelah api hilang (flag, aman rollover)
bool buzzerLedcTerpasang = false;  // true = kanal LEDC sedang terpasang di pin buzzer
unsigned int buzzerNada = 0;       // Nada yang sedang berbunyi (0 = diam)

// ---------- LCD I2C helper ----------
// Satu-satunya penulis LCD agar teks tidak tercecer; tiap baris dirapikan ke LCD_COLS.
LiquidCrystal_I2C lcd(LCD_ADDR, LCD_COLS, LCD_ROWS); // Objek LCD (alamat, kolom, baris)
const String LCD_API_B1 = "AWAS: ADA API";           // Baris 1 peringatan api
const String LCD_API_B2 = "Cek kelas!";              // Baris 2 peringatan api

// Teks non-api terakhir (dipulihkan saat api padam) + teks yang sedang tercetak.
// Mencegah instruksi (mis. "Enroll #id / Tempel jari 1/2") hilang ditimpa lcdSiap() saat api padam,
// sekaligus menghilangkan kedip LCD bila api aktif berbarengan dengan hitung mundur kartu.
String lcdNormalB1 = "Siap absen";   // Teks normal baris 1 (bukan peringatan api)
String lcdNormalB2 = "Jari / Kartu"; // Teks normal baris 2
String lcdTampilB1 = "";             // Teks yang saat ini tercetak di LCD (baris 1)
String lcdTampilB2 = "";             // Teks yang saat ini tercetak di LCD (baris 2)
bool lcdSudahTulis = false;          // false = LCD belum pernah ditulis sejak boot

void lcdTulis(const String &baris1, const String &baris2 = "") { // Tulis 1-2 baris ke LCD
  bool pesanApi = (baris1 == LCD_API_B1);       // Panggilan khusus dari tampilan peringatan api
  if (!pesanApi) {                              // Teks non-api selalu disimpan untuk dipulihkan
    lcdNormalB1 = baris1;
    lcdNormalB2 = baris2;
  }
  String b1 = flameApi ? LCD_API_B1 : baris1;   // Selama api aktif, peringatan menang di layar
  String b2 = flameApi ? LCD_API_B2 : baris2;
  b1 = b1.substring(0, LCD_COLS);               // Rapikan ke lebar LCD
  b2 = b2.substring(0, LCD_COLS);
  if (lcdSudahTulis && b1 == lcdTampilB1 && b2 == lcdTampilB2) return; // Sama: skip lcd.clear + I2C
  lcdTampilB1 = b1;                             // Ingat teks yang akan tercetak
  lcdTampilB2 = b2;
  lcdSudahTulis = true;
  lcd.clear();                                        // clear() sudah mengosongkan baris 2 bila kosong
  lcd.setCursor(0, 0);                                // Pindah kursor ke kolom 0 baris 1
  lcd.print(b1);                                      // Cetak baris 1 (maks 16 karakter)
  lcd.setCursor(0, 1);                                // Pindah kursor ke kolom 0 baris 2
  lcd.print(b2);                                      // Cetak baris 2 (kosong -> baris 2 tetap kosong)
}

void lcdSiap() { lcdTulis("Siap absen", "Jari / Kartu"); } // Layar siaga (otomatis jadi peringatan api bila flameApi)

// Konfigurasi pin UART2 pada ESP32 untuk berbicara dengan sensor R503
#define RX_PIN      16             // Pin GPIO16 (RX2 ESP32) menerima data dari kabel Kuning (TX R503)
#define TX_PIN      17             // Pin GPIO17 (TX2 ESP32) mengirim data ke kabel Hijau (RX R503)
#define WAKEUP_PIN   4             // Pin GPIO4 untuk sinyal sentuh/wakeup dari kabel Biru R503 (opsional)

// Membuka jalur komunikasi serial perangkat keras ke-2 (UART2) milik ESP32
HardwareSerial fpSerial(2);       // Objek UART2 ESP32 (UART0 dipakai untuk USB ke laptop)

// Membuat objek pengontrol sensor R503 yang terhubung di atas jalur UART2 (fpSerial)
Adafruit_Fingerprint finger(&fpSerial); // Semua perintah paket biner R503 lewat objek ini

// Konfigurasi SPI untuk reader RFID RC522 (satu board dengan soket R503).
// SCK=18, MISO=19, MOSI=23 (SPI default ESP32); SS & RST di bawah agar tidak
// bertabrakan dengan UART2 R503 (16/17) maupun pin wakeup (4).
#define RFID_SS_PIN   5            // GPIO5  -> SDA/SS RC522
#define RFID_RST_PIN  27           // GPIO27 -> RST RC522
#define CARD_WINDOW_MS 15000UL     // Jendela tempel kartu saat perintah CARD (15 detik)

MFRC522 rfid(RFID_SS_PIN, RFID_RST_PIN);  // Objek reader RFID

bool rfidSiap = false;            // false = reader tidak terdeteksi (lanjut tanpa kartu)
bool cardWindow = false;          // true = jendela daftar kartu sedang terbuka
uint32_t cardDeadline = 0;        // millis() batas akhir jendela daftar kartu
String lastCardUid = "";          // UID terakhir; cegah event CARD berulang saat kartu menempel terus
uint32_t lastCardAt = 0;          // millis() saat UID terakhir dikirim

// ---------- LED helper (ring RGB R503) ----------
// Mengatur cincin lampu LED pada sensor R503:
// Parameter LEDcontrol(mode, kecepatan, warna, jumlah_kedip)
void ledBiru()   { finger.LEDcontrol(FINGERPRINT_LED_BREATHING, 100, FINGERPRINT_LED_BLUE); }   // Biru bernapas: siaga / menunggu jari
void ledHijau()  { finger.LEDcontrol(FINGERPRINT_LED_ON, 0, FINGERPRINT_LED_PURPLE); }          // Nyala penuh: berhasil / cocok
void ledMerah()  { finger.LEDcontrol(FINGERPRINT_LED_FLASHING, 25, FINGERPRINT_LED_RED, 3); }   // Kedip merah 3x: gagal / ditolak
void ledMati()   { finger.LEDcontrol(FINGERPRINT_LED_OFF, 0, FINGERPRINT_LED_BLUE); }           // Mematikan cincin LED

// ---------- Utilitas Komunikasi USB Serial ke Laptop ----------
// Mengirim satu baris teks ke laptop (Python esp32_serial.py) dan memastikan buffer USB terkirim tuntas
void kirim(const String &baris) { // Satu-satunya jalan keluar pesan ke laptop
  Serial.println(baris);  // Kirim teks diakhiri newline ('\n') ke port USB (COM5)
  Serial.flush();         // Tunggu hingga seluruh byte benar-benar keluar dari buffer UART0
}

// Memformat pesan berformat "<PERINTAH> <id> <kode>" lalu mengirimkannya ke laptop
void kirimKode(const char *perintah, uint8_t id, uint8_t kode) { // Contoh: "ENROLL_OK 3 0"
  char buffer[48];        // Buffer sementara (cukup untuk perintah + 2 angka)
  snprintf(buffer, sizeof(buffer), "%s %u %u", perintah, id, kode); // Rakit string ke buffer
  kirim(buffer);          // Kirim ke laptop
}

// ---------- Pembacaan Sensor Api KY-026 (non-blocking, dipanggil tiap loop) ----------
// Sampel DO tiap FLAME_SAMPLE_MS (gerbang millis, bukan delay loop) -> debounce ~150 ms konsisten
// walau bacaApi() dipanggil dari helper jeda / tungguJari().
// Lapor "FLAME <0|1> <adc>" saat status berubah, atau tiap FLAME_REPORT_MS sebagai heartbeat.
void bacaApi() {
  uint32_t sekarang = millis();
  if (sekarang - flameSampelTerakhir >= FLAME_SAMPLE_MS) { // Sudah waktunya sampel baru
    flameSampelTerakhir = sekarang;
    bool mentah = FLAME_DO_ACTIVE_LOW ? (digitalRead(FLAME_DO_PIN) == LOW) : (digitalRead(FLAME_DO_PIN) == HIGH); // Pola aktif ikut konfigurasi
    if (mentah == flameMentah) {                           // Sampel sama dengan sebelumnya
      if (flameHitung < FLAME_DEBOUNCE) flameHitung++;     // Naikkan kepercayaan, berhenti di batas
    } else {                                               // Arah berubah: hitung ulang dari sampel berikut
      flameMentah = mentah;
      flameHitung = 0;                                     // Sampel transisi hanya penanda; 3 sampel berikut (~150 ms) yang mengunci status
    }

    if (flameHitung >= FLAME_DEBOUNCE && mentah != flameApi) { // Stabil & beda dari status terakhir
      flameApi = mentah;
      if (flameApi) {
        buzzerHoldAktif = false;                           // Api kembali: sirine dikendalikan flameApi
        buzzerHoldSampai = 0;
        lcdTulis(LCD_API_B1, LCD_API_B2);                  // Peringatan langsung ke LCD
      } else {
        buzzerHoldSampai = sekarang + BUZZER_HOLD_MS;      // Api hilang: sirine ditahan 3 dtk
        buzzerHoldAktif = true;
        lcdTulis(lcdNormalB1, lcdNormalB2);                // Pulihkan pesan normal (instruksi tidak hilang)
      }
      flameTerakhir = sekarang;                            // Laporan perubahan tidak perlu ditunda
      flameAdc = analogRead(FLAME_AO_PIN);                 // Nilai analog ikut dilaporkan untuk diagnosa
      kirim(String("FLAME ") + (flameApi ? "1 " : "0 ") + flameAdc);
      return;
    }
  }

  if (sekarang - flameTerakhir < FLAME_REPORT_MS) return;   // Belum perlu lapor (aman rollover unsigned)
  flameTerakhir = sekarang;
  flameAdc = analogRead(FLAME_AO_PIN);                     // Nilai analog ikut dilaporkan untuk diagnosa
  kirim(String("FLAME ") + (flameApi ? "1 " : "0 ") + flameAdc);
}

// ---------- Penggerak Buzzer Pasif (non-blocking, dipanggil tiap loop) ----------
// LEDC bawaan core ESP32 3.x: seluruh panggilan sinkron, jadi tidak ada race dengan
// pinMode()/digitalWrite() seperti pada tone()/noTone() (noTone asinkron di toneTask core 0).
// Diam = kanal LEDC dilepas + pin OUTPUT pada level diam eksplisit, supaya transistor
// tidak menarik arus DC saat boot/idle.
void buzzerDiam() {
  buzzerNada = 0;
  if (buzzerLedcTerpasang) {                                 // Masih ada kanal PWM terpasang
    ledcWriteTone(BUZZER_PIN, 0);                            // Duty 0 dulu (sinkron)
    ledcDetach(BUZZER_PIN);                                  // Lepas kanal LEDC dari pin
    buzzerLedcTerpasang = false;
  }
  pinMode(BUZZER_PIN, OUTPUT);                               // Pastikan pin jadi output
  digitalWrite(BUZZER_PIN, BUZZER_ACTIVE_LOW ? HIGH : LOW);  // Level diam sesuai jenis transistor modul
}

void buzzerNadaSet(unsigned int freq) {
  if (freq == buzzerNada) return;              // Sudah sesuai: jangan restart PWM
  if (freq == 0) { buzzerDiam(); return; }     // Diam = lepas LEDC + level diam eksplisit
  if (!buzzerLedcTerpasang) {                  // Pasang kanal LEDC sekali saat nada pertama
    // Resolusi 10 bit disamakan dengan ledcWriteTone(); buzzerNada sengaja belum di-set
    // supaya panggilan berikutnya mencoba pasang ulang bila ledcAttach gagal.
    if (!ledcAttach(BUZZER_PIN, freq, 10)) return;
    buzzerLedcTerpasang = true;
  }
  buzzerNada = freq;
  ledcWriteTone(BUZZER_PIN, freq);             // Nada pasif = PWM 50% pada freq (sinkron)
}

// Sirine api (2600/1800 Hz bergantian 250 ms) menang atas beep pendek absensi.
// Sirine tetap berbunyi BUZZER_HOLD_MS setelah api hilang agar kedip api tidak memutus bunyi.
void buzzerTick() {
  if (buzzerHoldAktif && (int32_t)(millis() - buzzerHoldSampai) >= 0) {
    buzzerHoldAktif = false;                   // Hold habis (aman rollover 32-bit)
  }
  bool sirine = flameApi || buzzerHoldAktif;   // Api aktif atau masih masa hold
  if (sirine) {
    buzzerBeepAktif = false;                   // Sirine menang: buang sisa beep absensi
    if (!buzzerSirineAktif) {                  // Baru mulai dari diam: nada pertama langsung bunyi
      buzzerSirineAktif = true;                // Wajib: penanda sirine berjalan agar blok ganti nada di bawah dieksekusi
      buzzerGanti = millis();
      buzzerNadaTinggi = true;
      buzzerNadaSet(2600);
      return;
    }
    if (millis() - buzzerGanti >= BUZZER_ALARM_MS) { // Giliran ganti nada
      buzzerGanti = millis();
      buzzerNadaTinggi = !buzzerNadaTinggi;
      buzzerNadaSet(buzzerNadaTinggi ? 2600 : 1800);
    }
    return;
  }
  buzzerSirineAktif = false;                   // Sirine (dan hold) selesai

  if (buzzerBeepAktif && (int32_t)(millis() - buzzerBeep) < 0) { // Beep absensi belum habis
    buzzerNadaSet(2400);
    return;
  }
  buzzerBeepAktif = false;
  buzzerNadaSet(0);                            // Tidak ada yang perlu dibunyikan
}

// Jeda non-blocking: tetap layani sensor api + sirine selama menunggu.
void jedaAktif(uint32_t ms) {
  uint32_t mulai = millis();
  while (millis() - mulai < ms) {              // Aman rollover (selisih unsigned)
    bacaApi();
    buzzerTick();
    delay(10);
  }
}

// ---------- Pembacaan Fisik Jari ----------
// Menunggu sampai permukaan kapasitif R503 menangkap gambar sidik jari (batas waktu default 15 detik)
uint8_t tungguJari(uint32_t timeout_ms = 15000) { // Blocking dengan batas waktu
  uint32_t mulai = millis();                          // Catat waktu mulai (ms sejak ESP32 hidup)
  while (millis() - mulai < timeout_ms) {             // Ulangi sampai batas waktu tercapai
    uint8_t p = finger.getImage();                    // Minta R503 memindai permukaan sensor kapasitif
    if (p == FINGERPRINT_OK) return FINGERPRINT_OK;   // Jari terdeteksi dan citra berhasil diambil
    if (p == FINGERPRINT_NOFINGER) { bacaApi(); buzzerTick(); delay(50); continue; } // Belum ada jari: tetap layani api/buzzer
    return p;                                         // Kembalikan kode error jika paket rusak / gambar buram
  }
  return FINGERPRINT_TIMEOUT;                         // Waktu habis (15 detik lewat tanpa jari ditempel)
}

// Menunggu sampai jari diangkat dari sensor agar 1 tempelan tidak terbaca berulang kali
void tungguJariAngkat(uint32_t timeout_ms = 4000) { // Dipakai antar tahap enroll & setelah verifikasi
  uint32_t mulai = millis();                          // Catat waktu mulai
  while (millis() - mulai < timeout_ms) {             // Ulangi maks 4 detik
    if (finger.getImage() == FINGERPRINT_NOFINGER) return; // Berhenti menunggu begitu permukaan sensor kosong
    bacaApi(); buzzerTick();                          // Api + sirine tetap responsif saat menunggu
    delay(50);                                        // Jeda antar pengecekan agar UART tidak jenuh
  }
}

// ---------- Enroll (Pendaftaran Sidik Jari Baru ke Memori Flash R503) ----------
// Alur standar R503 membutuhkan 2 kali tempel jari:
//   Tempel 1 -> diekstrak ke CharBuffer 1
//   Tempel 2 -> diekstrak ke CharBuffer 2
//   createModel() menggabungkan CharBuffer 1 & 2 menjadi 1 template utuh
//   storeModel(id) menyimpan template ke memori Flash internal R503 pada slot #id (1..200)
void enrollFinger(uint8_t id) {                   // Daftarkan jari ke slot 1..200
  kirim(String("PLACE ") + id);                       // Beri tahu laptop: minta siswa tempelkan jari ke-1
  ledBiru();                                          // Nyalakan ring biru sebagai tanda siap rekam
  lcdTulis(String("Enroll #") + id, "Tempel jari 1/2"); // Instruksi langkah 1 di LCD

  // Tahap 1: Ambil citra jari pertama dan ubah menjadi fitur minutiae di CharBuffer 1
  uint8_t p = tungguJari();                       // Tunggu tempelan pertama (maks 15 dtk)
  if (p != FINGERPRINT_OK) { lcdTulis(String("Enroll GAGAL#") + id, "Ulangi"); kirimKode("ENROLL_FAIL", id, p); ledMerah(); jedaAktif(1200); lcdSiap(); return; } // Gagal tahap 1: lapor kode, LED merah, kembali siaga

  p = finger.image2Tz(1);                             // Konversi gambar mentah ke titik fitur di slot RAM 1 (CharBuffer1)
  if (p != FINGERPRINT_OK) { lcdTulis(String("Enroll GAGAL#") + id, "Ulangi"); kirimKode("ENROLL_FAIL", id, p); ledMerah(); jedaAktif(1200); lcdSiap(); return; } // Ekstraksi gagal: gambar buram / paket rusak

  // Minta jari diangkat dulu supaya pengambilan kedua benar-benar posisi sampel baru
  kirim("REMOVE");                                // Beri tahu laptop: instruksikan siswa angkat jari
  lcdTulis(String("Enroll #") + id, "Angkat jari"); // Instruksi yang sama di LCD
  tungguJariAngkat();                             // Tunggu permukaan sensor kosong (maks 4 dtk)

  // Tahap 2: Ambil citra jari kedua dan ubah menjadi fitur minutiae di CharBuffer 2
  kirim(String("PLACE ") + id);                       // Minta siswa menempelkan jari yang sama untuk ke-2 kalinya
  lcdTulis(String("Enroll #") + id, "Tempel jari 2/2"); // Instruksi langkah 2 di LCD
  p = tungguJari();                               // Tunggu tempelan kedua (maks 15 dtk)
  if (p != FINGERPRINT_OK) { lcdTulis(String("Enroll GAGAL#") + id, "Ulangi"); kirimKode("ENROLL_FAIL", id, p); ledMerah(); jedaAktif(1200); lcdSiap(); return; } // Gagal tahap 2: batalkan, lapor kode

  p = finger.image2Tz(2);                             // Konversi gambar kedua ke titik fitur di slot RAM 2 (CharBuffer2)
  if (p != FINGERPRINT_OK) { lcdTulis(String("Enroll GAGAL#") + id, "Ulangi"); kirimKode("ENROLL_FAIL", id, p); ledMerah(); jedaAktif(1200); lcdSiap(); return; } // Ekstraksi kedua gagal

  // Tahap 3: Bandingkan CharBuffer1 & CharBuffer2; jika berasal dari jari yang sama, gabungkan jadi template
  p = finger.createModel();                       // Gabungkan 2 sampel jadi 1 template (gagal bila jari berbeda)
  if (p != FINGERPRINT_OK) { lcdTulis(String("Enroll GAGAL#") + id, "Ulangi"); kirimKode("ENROLL_FAIL", id, p); ledMerah(); jedaAktif(1200); lcdSiap(); return; } // Gagal: tempelan 1 & 2 tidak cocok

  // Tahap 4: Simpan template permanen ke memori Flash internal R503 pada nomor slot 'id' (1-200)
  p = finger.storeModel(id);                      // Tulis template ke Flash slot id
  if (p != FINGERPRINT_OK) { lcdTulis(String("Enroll GAGAL#") + id, "Ulangi"); kirimKode("ENROLL_FAIL", id, p); ledMerah(); jedaAktif(1200); lcdSiap(); return; } // Gagal simpan: Flash penuh / error tulis

  // Berhasil: kirim sinyal sukses ke Flask dan nyalakan lampu indikator
  kirimKode("ENROLL_OK", id, 0);                  // Kabari laptop: slot id terisi
  ledHijau();                                     // Ring hijau tanda sukses
  lcdTulis(String("Enroll OK #") + id, "Selesai"); // Konfirmasi di LCD
  jedaAktif(1200);                                // Beri waktu membaca konfirmasi (api/buzzer tetap hidup)
  ledMati();                                      // Matikan ring LED
  lcdSiap();                                      // Kembali ke layar siaga
}

// ---------- Verifikasi 1:N (Pencocokan Jari Saat Absensi 2 Faktor) ----------
// Dipanggil terus-menerus di loop(). Saat ada jari menempel, sensor mencari kecocokan di seluruh slot Flash.
void verifikasi() {                               // Cek jari tiap iterasi loop (non-blocking bila kosong)
  uint8_t p = finger.getImage();                      // Cek apakah ada jari di atas sensor
  if (p != FINGERPRINT_OK) return;                    // Kalau tidak ada jari, langsung keluar (non-blocking)

  p = finger.image2Tz();                              // Ekstrak titik minutiae jari ke CharBuffer1
  if (p != FINGERPRINT_OK) return;                    // Gambar kurang jelas: abaikan dan tunggu pembacaan berikutnya

  // Bandingkan CharBuffer1 terhadap seluruh template yang tersimpan di Flash R503 (pencarian 1:N di chip DSP sensor)
  p = finger.fingerSearch();                      // Cari di semua slot; hasil di finger.fingerID + confidence
  if (p == FINGERPRINT_OK) {                      // Ada yang cocok
    // Jari cocok dengan salah satu slot: kirim "MATCH <fingerID> <confidence>" ke Flask (esp32_serial.py)
    char buffer[48];                              // Buffer sementara pesan MATCH
    snprintf(buffer, sizeof(buffer), "MATCH %u %u", finger.fingerID, finger.confidence); // Rakit "MATCH <id> <skor>"
    kirim(buffer);                                // Kirim ke laptop
    ledHijau();                                   // Ring hijau: jari dikenali
    lcdTulis("Sidik jari OK", String("ID ") + finger.fingerID + " (" + finger.confidence + "%)"); // Tampilkan ID + skor
    buzzerBeep = millis() + BUZZER_OK_MS;         // Beep baru mulai SETELAH tulis I2C selesai -> durasi penuh 120 ms
    buzzerBeepAktif = true;
    jedaAktif(1000);                              // Beri waktu membaca hasil; beep 120 ms sempat berbunyi
    ledMati();                                    // Matikan ring LED
  } else {                                        // Tidak ada slot yang cocok
    // Jari tidak ada di database sensor: kirim "NOMATCH" agar Flask langsung menolak tanpa menunggu 30 detik
    kirim("NOMATCH");                             // Kabari laptop: jari asing
    ledMerah();                                   // Ring merah 3x kedip
    lcdTulis("Tidak dikenali", "Coba lagi");      // Minta tempel ulang di LCD
    jedaAktif(1000);                              // Beri waktu membaca pesan (api/buzzer tetap hidup)
    ledMati();                                    // Matikan ring LED
  }
  tungguJariAngkat();                                 // Wajib angkat jari dulu sebelum bisa memindai lagi
  jedaAktif(300);                                     // Debounce tambahan agar tidak memicu bacaan ganda
  lcdSiap();                                          // Kembali ke siaga (jadi peringatan api bila flameApi)
}

// ---------- Pembacaan Kartu RFID (non-blocking, dipanggil tiap loop) ----------
// UID sama tidak dikirim ulang lebih cepat dari 2 detik agar antrean serial
// tidak kebanjiran bacaan ganda saat kartu menempel terus.
String uidKeString(MFRC522::Uid *uid) {            // Ubah byte UID mentah jadi teks "AA:BB:CC:DD"
  String s = "";                                  // Penampung hasil
  for (byte i = 0; i < uid->size; i++) {          // Ulangi per byte UID (umumnya 4 byte)
    if (uid->uidByte[i] < 0x10) s += "0";         // Tambah nol di depan untuk nilai < 16
    s += String(uid->uidByte[i], HEX);            // Konversi byte ke 2 digit heksadesimal
    if (i + 1 < uid->size) s += ":";              // Pisahkan antar byte dengan ":"
  }
  s.toUpperCase();                                // Samakan huruf besar (konsisten dengan DB)
  return s;                                       // Kembalikan teks UID
}

void cekKartu() {                                 // Dipanggil tiap loop; keluar cepat bila tidak ada kartu
  if (!rfidSiap) return;                          // Reader tidak terdeteksi: lewati (fitur kartu nonaktif)
  if (!rfid.PICC_IsNewCardPresent()) return;    // Tidak ada kartu: keluar tanpa menyentuh SPI lagi
  if (!rfid.PICC_ReadCardSerial()) return;      // Gagal baca serial kartu
  String uid = uidKeString(&rfid.uid);            // Format UID mentah jadi teks
  rfid.PICC_HaltA();                            // Bebaskan kartu agar pembacaan berikutnya segar
  if (uid.length() == 0) return;                  // UID kosong: abaikan
  if (uid == lastCardUid && (millis() - lastCardAt) < 2000) return;  // Debounce 2 dtk
  lastCardUid = uid;                              // Ingat UID untuk debounce berikutnya
  lastCardAt = millis();                          // Catat waktu kirim

  if (cardWindow) {                               // Sedang dalam jendela daftar (perintah CARD)
    cardWindow = false;                         // Jendela daftar: hasil sekali pakai
    kirim(String("CARD_OK ") + uid);              // Kirim hasil ke face-service
    lcdTulis("Kartu terdaftar", uid);             // Konfirmasi di LCD
  } else {                                        // Di luar jendela: sesi 2FA nfc (verifikasi harian)
    kirim(String("CARD ") + uid);               // Di luar jendela: sesi 2FA yang menentukan pemilik
    lcdTulis("Kartu dibaca", uid);                // Tampilkan UID yang terbaca
  }
}

// ---------- Parser Perintah Serial dari Laptop (Flask / Serial Monitor) ----------
void prosesPerintah(String baris) {               // Jalankan satu perintah teks dari laptop
  baris.trim();                                       // Buang spasi/newline (\r\n) di awal & akhir baris
  if (baris.length() == 0) return;                // Baris kosong: abaikan

  // 1. PING / 'm': Cek koneksi dan hitung berapa template sidik jari yang tersimpan di R503
  if (baris == "PING" || baris == "m") {          // Alias 'm' untuk pengetesan manual cepat
    finger.getTemplateCount();                    // Baca jumlah template dari sensor
    kirim(String("PONG ") + finger.templateCount); // Balas "PONG <jumlah>"
    return;                                       // Selesai: jangan lanjut ke parser lain
  }

  // 2. LED_OK: Perintah dari Flask setelah absensi 2 faktor tercatat di SQLite
  if (baris == "LED_OK") {                        // Sinyal absensi sudah tersimpan di backend
    ledHijau();                                   // Ring hijau tanda sukses
    lcdTulis("Absensi tercatat", "Terima kasih"); // Ucapan di LCD
    kirim("LED_DONE");                                // Balas cepat: face-service menunggu maks 2 dtk
    jedaAktif(1800);                                  // Biar siswa sempat membaca (api/buzzer tetap hidup)
    ledMati();                                    // Matikan ring LED
    lcdSiap();                                        // Kembali ke tampilan siaga
    return;                                       // Selesai
  }

  // 3. CLEAR / 'c': Hapus seluruh template sidik jari di memori Flash R503
  if (baris == "CLEAR" || baris == "c") {         // Alias 'c' untuk penghapusan manual cepat
    uint8_t p = finger.emptyDatabase();           // Perintah hapus semua template ke sensor
    kirim(p == FINGERPRINT_OK ? String("CLEAR_OK 0") : String("CLEAR_FAIL ") + p); // Lapor hasil ke laptop
    lcdTulis(p == FINGERPRINT_OK ? "Semua template" : "Hapus GAGAL", p == FINGERPRINT_OK ? "sudah dihapus" : String("kode ") + p); // Tampilkan hasil di LCD
    return;                                       // Selesai
  }

  // 4. 'e': Mode interaktif khusus saat menguji manual dari Serial Monitor Arduino IDE
  if (baris == "e") {                             // Hanya huruf 'e' saja
    Serial.println("Masukkan ID (1-200):");       // Minta operator mengetik nomor slot
    while (!Serial.available()) { bacaApi(); buzzerTick(); delay(10); } // Tunggu ketikan; api/buzzer tetap hidup
    int id = Serial.parseInt();                   // Baca angka yang diketik
    while (Serial.available()) Serial.read();     // Buang sisa newline di buffer
    if (id >= 1 && id <= 200) {                   // Validasi rentang slot
      kirim(String("ENROLLING ") + id);           // Umumkan enroll dimulai
      enrollFinger((uint8_t)id);                  // Jalankan enroll (blokir sampai selesai)
    }
    return;                                       // Selesai
  }
  // 5a. CARD: buka jendela tempel kartu RFID (15 dtk). Hasil di loop() -> CARD_OK / CARD_TIMEOUT
  if (baris == "CARD") {                          // face-service meminta pembukaan jendela daftar kartu
    if (!rfidSiap) { kirim("CARD_FAIL 0"); return; } // Reader mati: langsung gagal
    cardWindow = true;                            // Buka jendela
    cardDeadline = millis() + CARD_WINDOW_MS;     // Set batas waktu 15 dtk dari sekarang
    lastCardUid = "";                             // kartu yang sama boleh dipakai lagi
    kirim("CARDWAIT");                            // Beri tahu laptop: jendela terbuka
    lcdTulis("Tempel kartu", "15 dtk");           // Instruksi di LCD
    return;                                       // Selesai
  }

  // 5b. CANCEL: tutup jendela kartu tanpa hasil (dipakai UI saat user membatalkan)
  if (baris == "CANCEL") {                        // Perintah batal dari face-service
    if (cardWindow) {                             // Hanya bila jendela memang terbuka
      cardWindow = false;                         // Tutup jendela
      kirim("CARD_TIMEOUT");                      // Lapor hasil: seperti habis waktu
    }
    return;                                       // Selesai (diam bila tidak ada jendela)
  }

  // 5c. LCD <baris1>|<baris2>: teks bebas dari laptop (mis. nama siswa / pesan sesi)
  if (baris.startsWith("LCD ")) {                 // Awalan "LCD " = perintah tampil teks
    String isi = baris.substring(4);              // Ambil teks setelah "LCD "
    int pisah = isi.indexOf('|');                 // Cari pemisah baris 1 dan 2
    if (pisah < 0) lcdTulis(isi);                 // Tanpa '|': tampilkan di baris 1 saja
    else lcdTulis(isi.substring(0, pisah), isi.substring(pisah + 1)); // Dengan '|': pecah jadi 2 baris
    return;                                       // Selesai (tanpa balasan ke laptop)
  }

  // Pisahkan kata perintah dan argumen angka ID (contoh: "ENROLL 3" -> perintah="ENROLL", id=3)
  int spasi = baris.indexOf(' ');                 // Cari spasi pertama pemisah perintah-argumen
  String perintah = (spasi < 0) ? baris : baris.substring(0, spasi); // Ambil kata perintah
  int id = (spasi < 0) ? -1 : baris.substring(spasi + 1).toInt(); // Ambil argumen angka (-1 bila tidak ada)

  // 5. ENROLL <id>: Dipanggil otomatis oleh Flask saat pendaftaran siswa / rekam sidik jari
  if (perintah == "ENROLL") {                     // Enroll jarak jauh dari UI
    if (id < 1 || id > 200) { kirim("ENROLL_FAIL 0 255"); return; } // Tolak slot di luar 1..200
    kirim(String("ENROLLING ") + id);           // Umumkan enroll dimulai
    enrollFinger((uint8_t)id);                  // Jalankan enroll (blokir sampai selesai)
    return;                                       // Selesai
  }

  // 6. DELETE <id> / 'd <id>': Hapus 1 slot template sidik jari tertentu
  if (perintah == "DELETE" || perintah == "d") { // Dua ejaan: perintah penuh & alias manual
    if (id < 1 || id > 200) { kirim("DELETE_FAIL 0 255"); return; } // Tolak slot di luar 1..200
    uint8_t p = finger.deleteModel((uint8_t)id);  // Perintah hapus slot ke sensor
    if (p == FINGERPRINT_OK) kirimKode("DELETE_OK", id, 0); // Sukses: "DELETE_OK <id> 0"
    else kirimKode("DELETE_FAIL", id, p);         // Gagal: "DELETE_FAIL <id> <kode>"
    return;                                       // Selesai
  }

  // Perintah tidak dikenali
  kirim(String("ERR_UNKNOWN ") + perintah);       // Balas error agar laptop tahu perintahnya salah
}

// ---------- Inisialisasi Awal (Dijalankan 1x Saat ESP32 Menyala / Reset) ----------
void setup() {                                    // Dijalankan sekali saat boot
  buzzerDiam();                                       // Pin buzzer = level diam eksplisit sejak boot (LEDC dilepas, anti arus DC)
  Serial.begin(115200);                               // Buka komunikasi USB ke laptop dengan kecepatan 115200 bps
  pinMode(WAKEUP_PIN, INPUT);                         // Set pin wakeup sebagai input
  fpSerial.begin(57600, SERIAL_8N1, RX_PIN, TX_PIN);  // Buka UART2 ke sensor R503 (baudrate bawaan R503 = 57600 bps)

  // Nyalakan LCD duluan agar proses boot terlihat di layar fisik
  Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN);           // Inisialisasi bus I2C di pin 21/22
  lcd.init();                                     // Inisialisasi driver LCD
  lcd.backlight();                                // Nyalakan lampu latar LCD
  lcdTulis("Smart Classroom", "Mulai...");        // Tampilkan status boot di LCD

  pinMode(FLAME_DO_PIN, FLAME_DO_ACTIVE_LOW ? INPUT_PULLUP : INPUT_PULLDOWN); // Aktif-HIGH -> PULLDOWN: DO lepas = LOW = aman (tanpa false alarm)
  analogSetAttenuation(ADC_11db);                     // Rentang ADC 0..~3.3V agar AO KY-026 tidak jenuh di 1.1V
  flameSampelTerakhir = millis() - FLAME_SAMPLE_MS;   // Sampel pertama langsung di loop berikutnya

  delay(300);                                         // Tunggu tegangan sensor KY-026 stabil setelah power-on (sebelum BOOT dilaporkan)
  kirim(String("BOOT ") + FW_VERSION);                // Kabari laptop bahwa ESP32 baru saja booting

  finger.begin(57600);                                // Inisialisasi library Adafruit_Fingerprint
  delay(100);                                     // Jeda singkat agar library siap

  // Pastikan sensor R503 merespons handshake password UART
  if (!finger.verifyPassword()) {                 // Tes kata sandi default sensor
    kirim("SENSOR_FAIL 0");                           // Jika kabel lepas / salah pin TX-RX, laporkan ke laptop
    lcdTulis("Sensor R503", "Tidak terdeteksi");      // Tampilkan diagnosa di LCD
    return;                                           // Jangan mengunci ESP32 di while(1) agar tetap bisa didiagnosis
  }

  // Sensor siap: baca jumlah template tersimpan dan nyalakan ring biru
  finger.getTemplateCount();                      // Baca jumlah template ke finger.templateCount
  kirim(String("READY ") + finger.templateCount); // Kabari laptop: siap + jumlah template

  // Inisialisasi reader RFID RC522 (bus SPI). Gagal -> firmware tetap jalan tanpa kartu.
  SPI.begin();                                    // Inisialisasi bus SPI (SCK=18, MISO=19, MOSI=23)
  rfid.PCD_Init();                                // Reset & inisialisasi chip RC522
  byte v = rfid.PCD_ReadRegister(MFRC522::VersionReg); // Baca register versi untuk deteksi reader
  rfidSiap = (v != 0x00 && v != 0xFF);             // 0x00/0xFF = tidak ada reader di bus SPI
  if (!rfidSiap) {                                // Reader tidak terpasang
    kirim("RFID_FAIL 0");                             // Reader tidak terdeteksi: cek 3.3V & kabel SPI
    lcdTulis("Siap absen", "Tanpa kartu");            // LCD: absensi jalan hanya dengan jari
  } else {                                        // Reader terdeteksi
    lcdSiap();                                    // LCD: tampilkan layar siaga penuh (jari + kartu)
  }
  ledBiru();                                      // Ring biru: tanda sistem siap
}

// ---------- Loop Utama (Berputar Terus-menerus Selama ESP32 Hidup) ----------
void loop() {                                     // Berputar selamanya selama ada daya
  // Prioritas 1: Jika ada perintah masuk dari laptop (PING, ENROLL, DELETE, CLEAR, LED_OK, CARD), jalankan dulu
  if (Serial.available()) {                       // Ada byte perintah di buffer USB
    String baris = Serial.readStringUntil('\n');  // Baca satu baris sampai newline
    prosesPerintah(baris);                        // Jalankan perintah (bisa blocking saat enroll)
    return; // Kembali ke awal loop setelah menyelesaikan perintah
  }

  // Prioritas 2: jendela daftar kartu lewat batas waktu -> lapor ke laptop
  if (cardWindow && (int32_t)(millis() - cardDeadline) >= 0) { // 15 dtk berlalu tanpa kartu ditempel (aman rollover)
    cardWindow = false;                           // Tutup jendela
    kirim("CARD_TIMEOUT");                        // Lapor habis waktu ke face-service
    lcdSiap();                                    // Kembali ke layar siaga
  } else if (cardWindow) {                        // Jendela masih terbuka
    // Hitung mundur non-blocking: tampilkan detik tersisa, tulis ulang hanya saat angka berubah
    static uint32_t lcdSisaTerakhir = 0xFFFFFFFF;  // Ingat angka terakhir (awal: nilai mustahil)
    uint32_t sisa = (cardDeadline - millis()) / 1000 + 1; // Sisa detik, dibulatkan ke atas
    if (sisa != lcdSisaTerakhir) {                // Angka berubah: baru tulis LCD
      lcdSisaTerakhir = sisa;                     // Ingat angka baru
      lcdTulis("Tempel kartu", String("Sisa ") + sisa + " dtk"); // Tampilkan hitung mundur
    }
  }

  // Prioritas 3: kartu RFID menempel (non-blocking)
  cekKartu();                                     // Cek reader RC522; kirim CARD / CARD_OK bila ada kartu

  // Prioritas 4: api KY-026 (sampel tiap 50 ms, debounce 3 sampel)
  bacaApi();                                      // Kirim FLAME saat status berubah, atau heartbeat tiap 10 dtk

  // Prioritas 5: bunyi (sirine api + hold 3 dtk menang atas beep absensi)
  buzzerTick();                                   // Non-blocking, tanpa delay

  // Prioritas 6: jari menempel untuk verifikasi absensi
  verifikasi();                                   // Cek sensor R503; kirim MATCH / NOMATCH bila ada jari

  delay(50); // Jeda 50 ms (~20 pengecekan per detik) agar trafik UART tidak jenuh
}
