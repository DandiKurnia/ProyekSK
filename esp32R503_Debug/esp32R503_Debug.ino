// ==================================================
// ESP32 + R503 Fingerprint — Program Debug & Pengambilan Data Pengamatan
// ==================================================
// Sketch standalone khusus Serial Monitor (115200 baud, line ending: Newline / Both NL & CR).
// Tidak memakai Wi-Fi, LCD, RFID, KY-026, atau buzzer — fokus isolasi sensor R503.
//
// Referensi konfigurasi & wiring produksi: esp32R503_Serial/esp32R503_Serial.ino (FW v1.5)
//   Board   : ESP32 Dev Module (FQBN: esp32:esp32:esp32)
//   Library : Adafruit Fingerprint Sensor Library (Adafruit_Fingerprint.h)
//   Wiring  :
//     VCC   -> 3.3V (WAJIB 3.3V)
//     GND   -> GND
//     TX    (kabel Kuning R503) -> GPIO16 (UART2 RX2 ESP32)
//     RX    (kabel Hijau  R503) -> GPIO17 (UART2 TX2 ESP32)
//     TOUCH (kabel Biru   R503) -> GPIO4  (WAKEUP_PIN, opsional)
//
// Format log CSV default (siap salin ke tabel pengamatan):
//   seq,timestamp_ms,event,status,finger_id,confidence,img_ms,tz_ms,search_ms,total_ms,wakeup_pin,err_code
// ==================================================

#include <Arduino.h>
#include <Adafruit_Fingerprint.h>

// ---------- Pin & Serial (sesuai esp32R503_Serial.ino) ----------
static const uint8_t  R503_RX_PIN     = 16;     // GPIO16 (RX2) <- kabel Kuning (TX R503)
static const uint8_t  R503_TX_PIN     = 17;     // GPIO17 (TX2) -> kabel Hijau (RX R503)
static const uint8_t  R503_WAKEUP_PIN = 4;      // GPIO4 <- kabel Biru (sentuh/wakeup, opsional)
static const uint32_t USB_BAUD        = 115200; // Baud rate Serial Monitor
static const uint32_t R503_BAUD       = 57600;  // Baud rate default UART2 R503

static const uint16_t SLOT_MIN        = 1;
static const uint16_t SLOT_MAX        = 200;
static const uint32_t SCAN_POLL_MS    = 50UL;   // Interval polling getImage() agar UART tidak jenuh
static const uint32_t LIFT_TIMEOUT_MS = 4000UL; // Batas tunggu jari diangkat setelah pindai

HardwareSerial fpSerial(2);
Adafruit_Fingerprint finger(&fpSerial);

// ---------- State Debug ----------
enum OutputMode { MODE_CSV, MODE_TABLE };

static bool       sensorSiap      = false;
static bool       autoScan        = true;
static OutputMode outputMode      = MODE_CSV;
static uint32_t   seqNo           = 0;
static uint32_t   lastPollMs      = 0;
static bool       awaitClearConfirm = false;

// ---------- LED Ring R503 Helper ----------
// Catatan: Adafruit_Fingerprint.h menyediakan warna RED (1), BLUE (2), PURPLE (3).
static void ledBiru()   { if (sensorSiap) finger.LEDcontrol(FINGERPRINT_LED_BREATHING, 100, FINGERPRINT_LED_BLUE); }
static void ledSukses() { if (sensorSiap) finger.LEDcontrol(FINGERPRINT_LED_ON, 0, FINGERPRINT_LED_PURPLE); }
static void ledGagal()  { if (sensorSiap) finger.LEDcontrol(FINGERPRINT_LED_FLASHING, 25, FINGERPRINT_LED_RED, 3); }
static void ledMati()   { if (sensorSiap) finger.LEDcontrol(FINGERPRINT_LED_OFF, 0, FINGERPRINT_LED_BLUE); }

// ---------- Terjemahan Kode Error Adafruit_Fingerprint ----------
static const char *kodeErrorTeks(uint8_t kode) {
  switch (kode) {
    case FINGERPRINT_OK:                  return "OK";
    case FINGERPRINT_PACKETRECIEVEERR:    return "PACKET_ERR";
    case FINGERPRINT_NOFINGER:            return "NO_FINGER";
    case FINGERPRINT_IMAGEFAIL:           return "IMAGE_FAIL";
    case FINGERPRINT_IMAGEMESS:           return "IMAGE_MESSY";
    case FINGERPRINT_FEATUREFAIL:         return "FEATURE_FAIL";
    case FINGERPRINT_NOMATCH:             return "NO_MATCH";
    case FINGERPRINT_NOTFOUND:            return "NOT_FOUND";
    case FINGERPRINT_ENROLLMISMATCH:      return "ENROLL_MISMATCH";
    case FINGERPRINT_BADLOCATION:         return "BAD_LOCATION";
    case FINGERPRINT_DBRANGEFAIL:         return "DB_RANGE_FAIL";
    case FINGERPRINT_UPLOADFEATUREFAIL:   return "UPLOAD_FEAT_FAIL";
    case FINGERPRINT_PACKETRESPONSEFAIL:  return "PKT_RESP_FAIL";
    case FINGERPRINT_UPLOADFAIL:          return "UPLOAD_FAIL";
    case FINGERPRINT_DELETEFAIL:          return "DELETE_FAIL";
    case FINGERPRINT_DBCLEARFAIL:         return "DB_CLEAR_FAIL";
    case FINGERPRINT_PASSFAIL:            return "PASS_FAIL";
    case FINGERPRINT_INVALIDIMAGE:        return "INVALID_IMAGE";
    case FINGERPRINT_FLASHERR:            return "FLASH_ERR";
    case FINGERPRINT_TIMEOUT:             return "TIMEOUT";
    default:                              return "ERR_OTHER";
  }
}

// ---------- Format Output Pengamatan ----------
static void cetakHeader() {
  if (outputMode == MODE_CSV) {
    Serial.println("seq,timestamp_ms,event,status,finger_id,confidence,img_ms,tz_ms,search_ms,total_ms,wakeup_pin,err_code");
  } else {
    Serial.println("+-----+------------+----------+--------------+------+------+--------+-------+-----------+----------+-----+----------+");
    Serial.println("| Seq | Time (ms)  | Event    | Status       |  ID  | Conf | Img ms | TZ ms | Search ms | Total ms | Wkp | ErrCode  |");
    Serial.println("+-----+------------+----------+--------------+------+------+--------+-------+-----------+----------+-----+----------+");
  }
}

static void catatBaris(const char *event,
                       const char *status,
                       int32_t fingerId,
                       int32_t confidence,
                       uint32_t imgMs,
                       uint32_t tzMs,
                       uint32_t searchMs,
                       uint32_t totalMs,
                       uint8_t errCode) {
  seqNo++;
  const uint32_t ts = millis();
  const int wakeupVal = digitalRead(R503_WAKEUP_PIN);

  if (outputMode == MODE_CSV) {
    Serial.printf("%lu,%lu,%s,%s,%ld,%ld,%lu,%lu,%lu,%lu,%d,0x%02X\n",
                  (unsigned long)seqNo,
                  (unsigned long)ts,
                  event,
                  status,
                  (long)fingerId,
                  (long)confidence,
                  (unsigned long)imgMs,
                  (unsigned long)tzMs,
                  (unsigned long)searchMs,
                  (unsigned long)totalMs,
                  wakeupVal,
                  (unsigned int)errCode);
  } else {
    Serial.printf("| %3lu | %10lu | %-8s | %-12s | %4ld | %4ld | %6lu | %5lu | %9lu | %8lu |  %d  | 0x%02X     |\n",
                  (unsigned long)seqNo,
                  (unsigned long)ts,
                  event,
                  status,
                  (long)fingerId,
                  (long)confidence,
                  (unsigned long)imgMs,
                  (unsigned long)tzMs,
                  (unsigned long)searchMs,
                  (unsigned long)totalMs,
                  wakeupVal,
                  (unsigned int)errCode);
  }
}

// ---------- Inisialisasi & Info Parameter R503 ----------
static void cetakStatusSensor() {
  Serial.println("# --- STATUS SENSOR R503 ---");
  Serial.printf("# UART2 RX=GPIO%u (Kuning/TX R503), TX=GPIO%u (Hijau/RX R503), WAKEUP=GPIO%u, Baud=%lu\n",
                R503_RX_PIN, R503_TX_PIN, R503_WAKEUP_PIN, (unsigned long)R503_BAUD);
  Serial.printf("# Wakeup pin saat ini : %d\n", digitalRead(R503_WAKEUP_PIN));
  Serial.printf("# Mode auto-scan      : %s\n", autoScan ? "ON" : "OFF");
  Serial.printf("# Format log          : %s\n", outputMode == MODE_CSV ? "CSV" : "TABLE");

  if (!sensorSiap) {
    Serial.println("# Handshake R503      : GAGAL (SENSOR_FAIL). Cek 3.3V, GND, dan TX/RX tidak tertukar.");
    Serial.println("# Ketik 'reinit' setelah memperbaiki kabel.");
    Serial.println("# --------------------------");
    return;
  }

  const uint8_t pParam = finger.getParameters();
  const uint8_t pCount = finger.getTemplateCount();
  Serial.println("# Handshake R503      : OK (verifyPassword berhasil)");
  if (pParam == FINGERPRINT_OK) {
    Serial.printf("# Status register     : 0x%04X\n", finger.status_reg);
    Serial.printf("# System ID           : 0x%04X\n", finger.system_id);
    Serial.printf("# Kapasitas template  : %u slot (slot operasional repo: %u..%u)\n",
                  finger.capacity, SLOT_MIN, SLOT_MAX);
    Serial.printf("# Security level      : %u (1=longgar .. 5=ketat)\n", finger.security_level);
    Serial.printf("# Device address      : 0x%08lX\n", (unsigned long)finger.device_addr);
    Serial.printf("# Packet length       : %u byte\n", finger.packet_len);
    Serial.printf("# Baud rate internal  : %u bps\n", finger.baud_rate);
  } else {
    Serial.printf("# Gagal baca parameter: %s (0x%02X)\n", kodeErrorTeks(pParam), pParam);
  }

  if (pCount == FINGERPRINT_OK) {
    Serial.printf("# Template tersimpan  : %u\n", finger.templateCount);
  } else {
    Serial.printf("# Gagal hitung slot   : %s (0x%02X)\n", kodeErrorTeks(pCount), pCount);
  }
  Serial.println("# --------------------------");
}

static bool initR503() {
  fpSerial.end();
  delay(20);
  fpSerial.begin(R503_BAUD, SERIAL_8N1, R503_RX_PIN, R503_TX_PIN);
  finger.begin(R503_BAUD);
  delay(100);

  const uint32_t t0 = millis();
  sensorSiap = finger.verifyPassword();
  const uint32_t elapsed = millis() - t0;

  if (sensorSiap) {
    finger.getParameters();
    finger.getTemplateCount();
    ledBiru();
    Serial.printf("# [INIT] R503 terdeteksi (%lu ms). Template tersimpan: %u / %u.\n",
                  (unsigned long)elapsed, finger.templateCount, finger.capacity);
  } else {
    Serial.printf("# [INIT] SENSOR_FAIL (%lu ms): R503 tidak merespons di UART2 GPIO%u/GPIO%u @ %lu bps.\n",
                  (unsigned long)elapsed, R503_RX_PIN, R503_TX_PIN, (unsigned long)R503_BAUD);
    Serial.println("# [INIT] Periksa VCC=3.3V, GND, Kuning->GPIO16, Hijau->GPIO17. Ketik 'reinit' untuk coba lagi.");
  }
  return sensorSiap;
}

// ---------- Helper Baca Jari ----------
static uint8_t tungguJari(uint32_t timeoutMs, uint32_t &imgDurationMs) {
  const uint32_t mulai = millis();
  while (millis() - mulai < timeoutMs) {
    const uint32_t tImg0 = millis();
    const uint8_t p = finger.getImage();
    imgDurationMs = millis() - tImg0;
    if (p == FINGERPRINT_OK) return FINGERPRINT_OK;
    if (p == FINGERPRINT_NOFINGER) {
      delay(50);
      continue;
    }
    return p;
  }
  imgDurationMs = millis() - mulai;
  return FINGERPRINT_TIMEOUT;
}

static void tungguJariAngkat(uint32_t timeoutMs = LIFT_TIMEOUT_MS) {
  const uint32_t mulai = millis();
  while (millis() - mulai < timeoutMs) {
    if (finger.getImage() == FINGERPRINT_NOFINGER) return;
    delay(50);
  }
}

// ---------- Proses Pencocokan 1:N (Scan) ----------
// Mengembalikan true jika ada jari yang diproses (cocok, tidak cocok, atau error).
static bool jalankanScan(bool blockingWait, uint32_t waitTimeoutMs) {
  if (!sensorSiap) {
    if (blockingWait) {
      Serial.println("# [ERR] Sensor belum siap. Jalankan 'reinit' dulu.");
    }
    return false;
  }

  uint32_t imgMs = 0;
  uint8_t p = FINGERPRINT_NOFINGER;
  const uint32_t tTotal0 = millis();

  if (blockingWait) {
    Serial.printf("# [SCAN] Tempelkan jari pada R503 (batas %lu ms)...\n", (unsigned long)waitTimeoutMs);
    p = tungguJari(waitTimeoutMs, imgMs);
    if (p == FINGERPRINT_TIMEOUT) {
      const uint32_t totalMs = millis() - tTotal0;
      catatBaris("SCAN", "TIMEOUT", -1, 0, imgMs, 0, 0, totalMs, p);
      return true;
    }
  } else {
    const uint32_t tImg0 = millis();
    p = finger.getImage();
    imgMs = millis() - tImg0;
    if (p == FINGERPRINT_NOFINGER) return false;
  }

  if (p != FINGERPRINT_OK) {
    const uint32_t totalMs = millis() - tTotal0;
    catatBaris("SCAN", kodeErrorTeks(p), -1, 0, imgMs, 0, 0, totalMs, p);
    ledGagal();
    delay(400);
    ledBiru();
    return true;
  }

  // Ekstraksi fitur minutiae ke CharBuffer 1
  const uint32_t tTz0 = millis();
  p = finger.image2Tz(1);
  const uint32_t tzMs = millis() - tTz0;
  if (p != FINGERPRINT_OK) {
    const uint32_t totalMs = millis() - tTotal0;
    catatBaris("SCAN", kodeErrorTeks(p), -1, 0, imgMs, tzMs, 0, totalMs, p);
    ledGagal();
    delay(600);
    tungguJariAngkat();
    ledBiru();
    return true;
  }

  // Pencarian 1:N di DSP internal R503
  const uint32_t tSearch0 = millis();
  p = finger.fingerSearch();
  const uint32_t searchMs = millis() - tSearch0;
  const uint32_t totalMs = millis() - tTotal0;

  if (p == FINGERPRINT_OK) {
    catatBaris("SCAN", "MATCH", (int32_t)finger.fingerID, (int32_t)finger.confidence,
               imgMs, tzMs, searchMs, totalMs, FINGERPRINT_OK);
    ledSukses();
    delay(600);
  } else if (p == FINGERPRINT_NOTFOUND) {
    catatBaris("SCAN", "NOMATCH", -1, 0, imgMs, tzMs, searchMs, totalMs, p);
    ledGagal();
    delay(600);
  } else {
    catatBaris("SCAN", kodeErrorTeks(p), -1, 0, imgMs, tzMs, searchMs, totalMs, p);
    ledGagal();
    delay(600);
  }

  tungguJariAngkat();
  delay(200);
  ledBiru();
  return true;
}

// ---------- Proses Enroll (2x Tempel) ----------
static void jalankanEnroll(uint16_t id) {
  if (!sensorSiap) {
    Serial.println("# [ERR] Sensor belum siap. Jalankan 'reinit' dulu.");
    return;
  }
  if (id < SLOT_MIN || id > SLOT_MAX) {
    Serial.printf("# [ERR] ID harus dalam rentang %u..%u.\n", SLOT_MIN, SLOT_MAX);
    return;
  }

  const uint32_t tAll0 = millis();
  uint32_t img1Ms = 0, tz1Ms = 0, img2Ms = 0, tz2Ms = 0, storeMs = 0;

  Serial.printf("# [ENROLL #%u] Langkah 1/2: Tempelkan jari (batas 15 dtk)...\n", id);
  ledBiru();
  uint8_t p = tungguJari(15000UL, img1Ms);
  if (p != FINGERPRINT_OK) {
    catatBaris("ENROLL", kodeErrorTeks(p), (int32_t)id, 0, img1Ms, 0, 0, millis() - tAll0, p);
    ledGagal(); delay(800); ledBiru();
    return;
  }

  uint32_t t0 = millis();
  p = finger.image2Tz(1);
  tz1Ms = millis() - t0;
  if (p != FINGERPRINT_OK) {
    catatBaris("ENROLL", kodeErrorTeks(p), (int32_t)id, 0, img1Ms, tz1Ms, 0, millis() - tAll0, p);
    ledGagal(); delay(800); ledBiru();
    return;
  }

  Serial.printf("# [ENROLL #%u] Sampel 1 OK (img=%lu ms, tz=%lu ms). Angkat jari...\n",
                id, (unsigned long)img1Ms, (unsigned long)tz1Ms);
  tungguJariAngkat(5000UL);
  delay(300);

  Serial.printf("# [ENROLL #%u] Langkah 2/2: Tempelkan jari yang SAMA (batas 15 dtk)...\n", id);
  p = tungguJari(15000UL, img2Ms);
  if (p != FINGERPRINT_OK) {
    catatBaris("ENROLL", kodeErrorTeks(p), (int32_t)id, 0, img1Ms + img2Ms, tz1Ms, 0, millis() - tAll0, p);
    ledGagal(); delay(800); ledBiru();
    return;
  }

  t0 = millis();
  p = finger.image2Tz(2);
  tz2Ms = millis() - t0;
  if (p != FINGERPRINT_OK) {
    catatBaris("ENROLL", kodeErrorTeks(p), (int32_t)id, 0, img1Ms + img2Ms, tz1Ms + tz2Ms, 0, millis() - tAll0, p);
    ledGagal(); delay(800); ledBiru();
    return;
  }

  t0 = millis();
  p = finger.createModel();
  if (p != FINGERPRINT_OK) {
    storeMs = millis() - t0;
    catatBaris("ENROLL", kodeErrorTeks(p), (int32_t)id, 0, img1Ms + img2Ms, tz1Ms + tz2Ms, storeMs, millis() - tAll0, p);
    ledGagal(); delay(800); ledBiru();
    return;
  }

  p = finger.storeModel(id);
  storeMs = millis() - t0;
  const uint32_t totalMs = millis() - tAll0;
  if (p == FINGERPRINT_OK) {
    finger.getTemplateCount();
    catatBaris("ENROLL", "ENROLL_OK", (int32_t)id, 0, img1Ms + img2Ms, tz1Ms + tz2Ms, storeMs, totalMs, FINGERPRINT_OK);
    Serial.printf("# [ENROLL #%u] Berhasil disimpan. Total template: %u\n", id, finger.templateCount);
    ledSukses(); delay(800);
  } else {
    catatBaris("ENROLL", kodeErrorTeks(p), (int32_t)id, 0, img1Ms + img2Ms, tz1Ms + tz2Ms, storeMs, totalMs, p);
    ledGagal(); delay(800);
  }
  tungguJariAngkat();
  ledBiru();
}

// ---------- Bantuan & Menu Perintah ----------
static void cetakBantuan() {
  Serial.println("# ================= MENU DEBUG R503 =================");
  Serial.println("# h / help              : Tampilkan menu bantuan");
  Serial.println("# s / status            : Cek koneksi, parameter sensor, jumlah template");
  Serial.println("# auto / scan           : Toggle mode pindai otomatis (ON/OFF)");
  Serial.println("# r / once              : Pindai 1x (tunggu jari maks 15 dtk)");
  Serial.println("# e <id> / enroll <id>  : Daftarkan sidik jari ke slot 1..200");
  Serial.println("# d <id> / delete <id>  : Hapus 1 slot template (1..200)");
  Serial.println("# c / clear             : Hapus SEMUA template (butuh konfirmasi 'CLEAR YES')");
  Serial.println("# led <biru|ungu|merah|mati|test> : Uji cincin LED R503");
  Serial.println("# mode <csv|table>      : Ubah format log (default: csv)");
  Serial.println("# header                : Cetak ulang baris header log");
  Serial.println("# reset_seq             : Reset nomor urut (seq) ke 0");
  Serial.println("# reinit                : Ulangi inisialisasi UART2 & handshake R503");
  Serial.println("# ===================================================");
}

static void prosesPerintah(String baris) {
  baris.trim();
  if (baris.length() == 0) return;

  String upper = baris;
  upper.toUpperCase();

  // Konfirmasi hapus semua template
  if (awaitClearConfirm) {
    awaitClearConfirm = false;
    if (upper == "CLEAR YES") {
      if (!sensorSiap) {
        Serial.println("# [ERR] Sensor belum siap.");
        return;
      }
      const uint32_t t0 = millis();
      const uint8_t p = finger.emptyDatabase();
      const uint32_t dt = millis() - t0;
      if (p == FINGERPRINT_OK) {
        finger.getTemplateCount();
        catatBaris("CLEAR", "CLEAR_OK", -1, 0, 0, 0, dt, dt, FINGERPRINT_OK);
        Serial.println("# [CLEAR] Semua template berhasil dihapus.");
      } else {
        catatBaris("CLEAR", kodeErrorTeks(p), -1, 0, 0, 0, dt, dt, p);
      }
      return;
    }
    Serial.println("# [CLEAR] Dibatalkan.");
    return;
  }

  // Pisah kata pertama dan argumen
  const int spasi = baris.indexOf(' ');
  String cmd = (spasi < 0) ? baris : baris.substring(0, spasi);
  String arg = (spasi < 0) ? "" : baris.substring(spasi + 1);
  cmd.toLowerCase();
  arg.trim();

  if (cmd == "h" || cmd == "help" || cmd == "?") {
    cetakBantuan();
    return;
  }
  if (cmd == "s" || cmd == "status" || cmd == "m" || cmd == "ping") {
    cetakStatusSensor();
    return;
  }
  if (cmd == "reinit") {
    initR503();
    cetakStatusSensor();
    return;
  }
  if (cmd == "auto" || cmd == "scan") {
    if (arg.equalsIgnoreCase("on")) autoScan = true;
    else if (arg.equalsIgnoreCase("off")) autoScan = false;
    else autoScan = !autoScan;
    Serial.printf("# [CFG] Auto-scan: %s\n", autoScan ? "ON" : "OFF");
    return;
  }
  if (cmd == "r" || cmd == "once") {
    jalankanScan(true, 15000UL);
    return;
  }
  if (cmd == "e" || cmd == "enroll") {
    if (arg.length() == 0) {
      Serial.println("# [USAGE] Ketik: e <id> (contoh: e 1)");
      return;
    }
    const long id = arg.toInt();
    if (id < SLOT_MIN || id > SLOT_MAX) {
      Serial.printf("# [ERR] ID tidak valid (%ld). Rentang: %u..%u.\n", id, SLOT_MIN, SLOT_MAX);
      return;
    }
    jalankanEnroll((uint16_t)id);
    return;
  }
  if (cmd == "d" || cmd == "delete") {
    if (!sensorSiap) { Serial.println("# [ERR] Sensor belum siap."); return; }
    if (arg.length() == 0) {
      Serial.println("# [USAGE] Ketik: d <id> (contoh: d 1)");
      return;
    }
    const long id = arg.toInt();
    if (id < SLOT_MIN || id > SLOT_MAX) {
      Serial.printf("# [ERR] ID tidak valid (%ld). Rentang: %u..%u.\n", id, SLOT_MIN, SLOT_MAX);
      return;
    }
    const uint32_t t0 = millis();
    const uint8_t p = finger.deleteModel((uint16_t)id);
    const uint32_t dt = millis() - t0;
    if (p == FINGERPRINT_OK) {
      finger.getTemplateCount();
      catatBaris("DELETE", "DELETE_OK", (int32_t)id, 0, 0, 0, dt, dt, FINGERPRINT_OK);
      Serial.printf("# [DELETE] Slot #%ld dihapus. Sisa template: %u\n", id, finger.templateCount);
    } else {
      catatBaris("DELETE", kodeErrorTeks(p), (int32_t)id, 0, 0, 0, dt, dt, p);
    }
    return;
  }
  if (cmd == "c" || cmd == "clear") {
    awaitClearConfirm = true;
    Serial.println("# [PERINGATAN] Akan menghapus SEMUA template di memori Flash R503!");
    Serial.println("# Ketik persis 'CLEAR YES' untuk konfirmasi, atau perintah lain untuk batal.");
    return;
  }
  if (cmd == "led") {
    if (!sensorSiap) { Serial.println("# [ERR] Sensor belum siap."); return; }
    arg.toLowerCase();
    if (arg == "biru" || arg == "blue") {
      ledBiru();
      Serial.println("# [LED] Biru bernapas.");
    } else if (arg == "ungu" || arg == "purple" || arg == "ok") {
      ledSukses();
      Serial.println("# [LED] Ungu menyala.");
    } else if (arg == "merah" || arg == "red") {
      ledGagal();
      Serial.println("# [LED] Merah berkedip 3x.");
    } else if (arg == "mati" || arg == "off") {
      ledMati();
      Serial.println("# [LED] Mati.");
    } else if (arg == "test") {
      Serial.println("# [LED] Uji urutan: biru -> ungu -> merah -> biru...");
      ledBiru();   delay(700);
      ledSukses(); delay(700);
      ledGagal();  delay(900);
      ledBiru();
      Serial.println("# [LED] Selesai.");
    } else {
      Serial.println("# [USAGE] led <biru|ungu|merah|mati|test>");
    }
    return;
  }
  if (cmd == "mode") {
    arg.toLowerCase();
    if (arg == "csv") {
      outputMode = MODE_CSV;
      Serial.println("# [CFG] Format output: CSV");
      cetakHeader();
    } else if (arg == "table") {
      outputMode = MODE_TABLE;
      Serial.println("# [CFG] Format output: TABLE");
      cetakHeader();
    } else {
      Serial.println("# [USAGE] mode <csv|table>");
    }
    return;
  }
  if (cmd == "header") {
    cetakHeader();
    return;
  }
  if (cmd == "reset_seq") {
    seqNo = 0;
    Serial.println("# [CFG] Nomor urut (seq) direset ke 0.");
    cetakHeader();
    return;
  }

  Serial.printf("# [ERR] Perintah tidak dikenal: '%s'. Ketik 'h' untuk bantuan.\n", baris.c_str());
}

// ---------- Setup & Loop ----------
void setup() {
  Serial.begin(USB_BAUD);
  delay(800);
  pinMode(R503_WAKEUP_PIN, INPUT);

  Serial.println();
  Serial.println("# ========================================================");
  Serial.println("# ESP32 + R503 FINGERPRINT — DEBUG & DATA PENGAMATAN");
  Serial.println("# ========================================================");

  initR503();
  cetakStatusSensor();
  cetakBantuan();
  Serial.println("# Tempelkan jari untuk mulai mencatat data pengamatan...");
  cetakHeader();
}

void loop() {
  if (Serial.available()) {
    String baris = Serial.readStringUntil('\n');
    prosesPerintah(baris);
    return;
  }

  if (autoScan && sensorSiap) {
    const uint32_t now = millis();
    if (now - lastPollMs >= SCAN_POLL_MS) {
      lastPollMs = now;
      jalankanScan(false, 0);
    }
  }
}
