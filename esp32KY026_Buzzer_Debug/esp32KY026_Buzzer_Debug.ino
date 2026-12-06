// ==================================================
// ESP32 + KY-026 (Flame Sensor) + Buzzer Pasif — Program Debug & Data Pengamatan
// ==================================================
// Sketch standalone khusus Serial Monitor (115200 baud, line ending: Newline / Both NL & CR).
// Fokus pengujian sensor api KY-026 (DO + AO) dan respon buzzer pasif 3-pin tanpa R503/LCD/RFID.
//
// Referensi konfigurasi & wiring produksi: esp32R503_Serial/esp32R503_Serial.ino (FW v1.5)
//   Board   : ESP32 Dev Module (FQBN: esp32:esp32:esp32, Core ESP32 3.x untuk API LEDC)
//   Library : Tidak membutuhkan library eksternal (hanya core Arduino ESP32)
//   Wiring  :
//     KY-026 VCC -> 3.3V (WAJIB 3.3V, jangan 5V agar aman untuk pin ESP32)
//     KY-026 GND -> GND
//     KY-026 DO  -> GPIO13 (INPUT_PULLDOWN, aktif HIGH: HIGH = api terdeteksi;
//                 ubah 'doactivelow 1' untuk varian aktif LOW -> INPUT_PULLUP)
//     KY-026 AO  -> GPIO34 (ADC1 input-only, atenuasi 11 dB, rentang 0..4095)
//     Buzzer VCC -> 3.3V
//     Buzzer GND -> GND
//     Buzzer SIG -> GPIO25 (PWM LEDC core 3.x; BUZZER_ACTIVE_LOW=false untuk modul NPN)
//
// Format log CSV default (siap salin ke tabel pengamatan):
//   seq,timestamp_ms,ao_raw,ao_mv,do_pin,flame_raw,flame_debounced,buzzer_state,buzzer_freq_hz,hold_rem_ms
// ==================================================

#include <Arduino.h>

// ---------- Pin & Konstanta (sesuai esp32R503_Serial.ino v1.5) ----------
static const uint32_t USB_BAUD          = 115200;
static const uint8_t  FLAME_DO_PIN      = 13;     // GPIO13 <- DO KY-026 (polaritas lihat flameDoActiveLow)
static const uint8_t  FLAME_AO_PIN      = 34;     // GPIO34 <- AO KY-026 (ADC1, 0..4095)
static const uint8_t  BUZZER_PIN        = 25;     // GPIO25 -> SIG/I/O buzzer pasif 3-pin

static const bool     DEFAULT_BUZZER_ACTIVE_LOW = false; // false=NPN (diam LOW), true=PNP (diam HIGH)
static const uint32_t FLAME_SAMPLE_MS   = 50UL;   // Interval sampel DO untuk debounce (~50 ms)
static const uint8_t  FLAME_DEBOUNCE    = 3;      // 3 sampel konsisten berturut-turut (~150 ms)
static const uint32_t BUZZER_ALARM_MS   = 250UL;  // Pergantian nada sirine tiap 250 ms
static const uint32_t BUZZER_OK_MS      = 120UL;  // Durasi beep uji pendek
static const uint32_t DEFAULT_HOLD_MS   = 3000UL; // Sirine ditahan 3 dtk setelah api hilang
static const uint32_t DEFAULT_LOG_MS    = 500UL;  // Interval cetak log berkala (ms)
static const uint32_t HEARTBEAT_MS      = 10000UL;// Heartbeat pada mode 'change'
static const uint8_t  AO_AVG_SAMPLES    = 4;      // Rata-rata pembacaan ADC untuk meredam riak

static const unsigned int FREQ_SIREN_HI = 2600;   // Nada tinggi sirine (sama dengan FW v1.5)
static const unsigned int FREQ_SIREN_LO = 1800;   // Nada rendah sirine (sama dengan FW v1.5)
static const unsigned int FREQ_BEEP     = 2400;   // Nada beep uji (sama dengan FW v1.5)

// ---------- Mode & State ----------
enum LogMode    { LOG_CSV, LOG_TABLE, LOG_CHANGE };
enum BuzzerMode { BUZ_AUTO, BUZ_MANUAL_ON, BUZ_MANUAL_OFF, BUZ_MANUAL_SIREN };

static LogMode    logMode           = LOG_CSV;
static bool       logEnabled        = true;
static uint32_t   logIntervalMs     = DEFAULT_LOG_MS;
static uint32_t   lastLogMs         = 0;
static uint32_t   seqNo             = 0;

// State sensor api KY-026
static bool       flameApi          = false;  // Status api terkonfirmasi (setelah debounce)
static bool       flameMentah       = false;  // Status sampel DO terakhir
static uint8_t    flameHitung       = 0;
static uint32_t   flameSampelLastMs = 0;
static int        lastAoRaw         = 0;
static uint32_t   lastAoMv          = 0;
// Polaritas DO KY-026 (runtime, bisa diubah lewat perintah 'doactivelow <0|1>')
//   false = modul komparator DO aktif HIGH (default hardware user: api -> HIGH)
//   true  = varian modul DO aktif LOW
static bool       flameDoActiveLow   = false;
static int        lastDoLevel       = HIGH;

// State buzzer pasif 3-pin (LEDC ESP32 core 3.x)
static BuzzerMode buzzerMode        = BUZ_AUTO;
static bool       buzzerActiveLow   = DEFAULT_BUZZER_ACTIVE_LOW;
static uint32_t   buzzerHoldMs      = DEFAULT_HOLD_MS;
static bool       buzzerNadaTinggi  = false;
static bool       buzzerSirineAktif = false;
static uint32_t   buzzerGantiMs     = 0;
static bool       buzzerHoldAktif   = false;
static uint32_t   buzzerHoldSampai  = 0;
static bool       buzzerBeepAktif   = false;
static uint32_t   buzzerBeepSampai  = 0;
static uint32_t   manualSirenUntil  = 0;
static bool       buzzerLedcAttached = false;
static unsigned int buzzerFreq      = 0;

// ---------- Penggerak Buzzer Pasif (LEDC Core ESP32 3.x) ----------
static void buzzerDiam() {
  buzzerFreq = 0;
  if (buzzerLedcAttached) {
    ledcWriteTone(BUZZER_PIN, 0);
    ledcDetach(BUZZER_PIN);
    buzzerLedcAttached = false;
  }
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, buzzerActiveLow ? HIGH : LOW);
}

static void buzzerNadaSet(unsigned int freq) {
  if (freq == buzzerFreq) return;
  if (freq == 0) {
    buzzerDiam();
    return;
  }
  if (!buzzerLedcAttached) {
    if (!ledcAttach(BUZZER_PIN, freq, 10)) return;
    buzzerLedcAttached = true;
  }
  buzzerFreq = freq;
  ledcWriteTone(BUZZER_PIN, freq);
}

static uint32_t sisaHoldMs(uint32_t now) {
  if (!buzzerHoldAktif) return 0;
  const int32_t diff = (int32_t)(buzzerHoldSampai - now);
  return diff > 0 ? (uint32_t)diff : 0;
}

static const char *buzzerStateLabel() {
  if (buzzerMode == BUZ_MANUAL_OFF) return "MUTE";
  if (buzzerMode == BUZ_MANUAL_ON)  return "MANUAL_ON";
  if (buzzerMode == BUZ_MANUAL_SIREN) return "TEST_SIREN";
  if (flameApi) return "ALARM_FIRE";
  if (buzzerHoldAktif) return "ALARM_HOLD";
  if (buzzerBeepAktif) return "TEST_BEEP";
  return "IDLE";
}

static void jalankanSirine(uint32_t now) {
  if (!buzzerSirineAktif) {
    buzzerSirineAktif = true;
    buzzerGantiMs = now;
    buzzerNadaTinggi = true;
    buzzerNadaSet(FREQ_SIREN_HI);
    return;
  }
  if (now - buzzerGantiMs >= BUZZER_ALARM_MS) {
    buzzerGantiMs = now;
    buzzerNadaTinggi = !buzzerNadaTinggi;
    buzzerNadaSet(buzzerNadaTinggi ? FREQ_SIREN_HI : FREQ_SIREN_LO);
  }
}

static void buzzerTick(uint32_t now) {
  if (buzzerHoldAktif && (int32_t)(now - buzzerHoldSampai) >= 0) {
    buzzerHoldAktif = false;
    Serial.printf("# [EVENT] t=%lu ms | HOLD_END (sirine berhenti)\n", (unsigned long)now);
  }

  if (buzzerMode == BUZ_MANUAL_OFF) {
    buzzerSirineAktif = false;
    buzzerBeepAktif = false;
    buzzerNadaSet(0);
    return;
  }

  if (buzzerMode == BUZ_MANUAL_ON) {
    buzzerSirineAktif = false;
    buzzerNadaSet(FREQ_BEEP);
    return;
  }

  if (buzzerMode == BUZ_MANUAL_SIREN) {
    if ((int32_t)(now - manualSirenUntil) >= 0) {
      buzzerMode = BUZ_AUTO;
      buzzerSirineAktif = false;
      Serial.printf("# [BUZ] Uji sirine selesai, kembali ke mode AUTO.\n");
    } else {
      jalankanSirine(now);
      return;
    }
  }

  // Mode AUTO (sesuai FW v1.5): sirine api + hold menang atas beep uji
  const bool sirine = flameApi || buzzerHoldAktif;
  if (sirine) {
    buzzerBeepAktif = false;
    jalankanSirine(now);
    return;
  }
  buzzerSirineAktif = false;

  if (buzzerBeepAktif && (int32_t)(now - buzzerBeepSampai) < 0) {
    buzzerNadaSet(FREQ_BEEP);
    return;
  }
  buzzerBeepAktif = false;
  buzzerNadaSet(0);
}

// ---------- Pembacaan Sensor KY-026 ----------
static void bacaAnalogAO() {
  uint32_t sumRaw = 0;
  uint32_t sumMv  = 0;
  for (uint8_t i = 0; i < AO_AVG_SAMPLES; i++) {
    sumRaw += (uint32_t)analogRead(FLAME_AO_PIN);
    sumMv  += analogReadMilliVolts(FLAME_AO_PIN);
  }
  lastAoRaw = (int)(sumRaw / AO_AVG_SAMPLES);
  lastAoMv  = sumMv / AO_AVG_SAMPLES;
}

// Terapkan mode pin DO sesuai polaritas: aktif-HIGH -> PULLDOWN (kabel lepas = LOW = aman),
// aktif-LOW -> PULLUP (kabel lepas = HIGH = aman).
static void terapkanPinFlameDo() {
  pinMode(FLAME_DO_PIN, flameDoActiveLow ? INPUT_PULLUP : INPUT_PULLDOWN);
}

static bool apiMentahDariLevel(int lvl) {
  return flameDoActiveLow ? (lvl == LOW) : (lvl == HIGH);
}

// Mengembalikan true bila status api terkonfirmasi (debounced) berubah
static bool bacaApi(uint32_t now) {
  if (now - flameSampelLastMs < FLAME_SAMPLE_MS) return false;
  flameSampelLastMs = now;

  lastDoLevel = digitalRead(FLAME_DO_PIN);
  const bool mentah = apiMentahDariLevel(lastDoLevel);
  if (mentah == flameMentah) {
    if (flameHitung < FLAME_DEBOUNCE) flameHitung++;
  } else {
    flameMentah = mentah;
    flameHitung = 0;
  }

  if (flameHitung >= FLAME_DEBOUNCE && mentah != flameApi) {
    flameApi = mentah;
    bacaAnalogAO();
    if (flameApi) {
      buzzerHoldAktif = false;
      buzzerHoldSampai = 0;
      Serial.printf("# [EVENT] t=%lu ms | FLAME_ON (DO=%s, AO=%d / %lu mV)\n",
                    (unsigned long)now, lastDoLevel == LOW ? "LOW" : "HIGH", lastAoRaw, (unsigned long)lastAoMv);
    } else {
      if (buzzerHoldMs > 0) {
        buzzerHoldSampai = now + buzzerHoldMs;
        buzzerHoldAktif = true;
        Serial.printf("# [EVENT] t=%lu ms | FLAME_OFF -> HOLD %lu ms (DO=%s, AO=%d / %lu mV)\n",
                      (unsigned long)now, (unsigned long)buzzerHoldMs,
                      lastDoLevel == LOW ? "LOW" : "HIGH", lastAoRaw, (unsigned long)lastAoMv);
      } else {
        buzzerHoldAktif = false;
        Serial.printf("# [EVENT] t=%lu ms | FLAME_OFF (DO=%s, AO=%d / %lu mV)\n",
                      (unsigned long)now, lastDoLevel == LOW ? "LOW" : "HIGH", lastAoRaw, (unsigned long)lastAoMv);
      }
    }
    return true;
  }
  return false;
}

// ---------- Output Pengamatan ----------
static void cetakHeader() {
  if (logMode == LOG_TABLE) {
    Serial.println("+-----+------------+--------+--------+--------+-----------+-----------+------------+---------+----------+");
    Serial.println("| Seq | Time (ms)  | AO Raw | AO(mV) | DO Pin | Flame Raw | Flame Deb | Buzzer     | Freq Hz | Hold(ms) |");
    Serial.println("+-----+------------+--------+--------+--------+-----------+-----------+------------+---------+----------+");
  } else {
    Serial.println("seq,timestamp_ms,ao_raw,ao_mv,do_pin,flame_raw,flame_debounced,buzzer_state,buzzer_freq_hz,hold_rem_ms");
  }
}

static void cetakBaris(uint32_t now) {
  bacaAnalogAO();
  lastDoLevel = digitalRead(FLAME_DO_PIN);
  const bool rawFlameNow = apiMentahDariLevel(lastDoLevel);
  const uint32_t holdRem = sisaHoldMs(now);
  seqNo++;

  if (logMode == LOG_TABLE) {
    Serial.printf("| %3lu | %10lu | %6d | %6lu | %-6s | %-9s | %-9s | %-10s | %7u | %8lu |\n",
                  (unsigned long)seqNo,
                  (unsigned long)now,
                  lastAoRaw,
                  (unsigned long)lastAoMv,
                  lastDoLevel == LOW ? "LOW" : "HIGH",
                  rawFlameNow ? "API" : "AMAN",
                  flameApi ? "API" : "AMAN",
                  buzzerStateLabel(),
                  buzzerFreq,
                  (unsigned long)holdRem);
  } else {
    Serial.printf("%lu,%lu,%d,%lu,%d,%d,%d,%s,%u,%lu\n",
                  (unsigned long)seqNo,
                  (unsigned long)now,
                  lastAoRaw,
                  (unsigned long)lastAoMv,
                  lastDoLevel == LOW ? 0 : 1,
                  rawFlameNow ? 1 : 0,
                  flameApi ? 1 : 0,
                  buzzerStateLabel(),
                  buzzerFreq,
                  (unsigned long)holdRem);
  }
}

// ---------- Status & Bantuan ----------
static const char *logModeNama() {
  switch (logMode) {
    case LOG_CSV:    return "CSV (periodik)";
    case LOG_TABLE:  return "TABLE (periodik)";
    case LOG_CHANGE: return "CHANGE (saat berubah + heartbeat 10 dtk)";
    default:         return "?";
  }
}

static void cetakStatus() {
  const uint32_t now = millis();
  bacaAnalogAO();
  lastDoLevel = digitalRead(FLAME_DO_PIN);
  Serial.println("# --- STATUS KY-026 + BUZZER ---");
  Serial.printf("# Pin KY-026      : DO=GPIO%u (%s, aktif %s), AO=GPIO%u (ADC1, 11dB)\n",
                FLAME_DO_PIN, flameDoActiveLow ? "INPUT_PULLUP" : "INPUT_PULLDOWN",
                flameDoActiveLow ? "LOW" : "HIGH", FLAME_AO_PIN);
  Serial.printf("# Pin Buzzer      : SIG=GPIO%u (LEDC 10-bit), active_low=%s\n",
                BUZZER_PIN, buzzerActiveLow ? "true (PNP)" : "false (NPN)");
  Serial.printf("# Debounce / Hold : %u sampel x %lu ms (~%lu ms) | hold=%lu ms\n",
                FLAME_DEBOUNCE, (unsigned long)FLAME_SAMPLE_MS,
                (unsigned long)(FLAME_DEBOUNCE * FLAME_SAMPLE_MS), (unsigned long)buzzerHoldMs);
  Serial.printf("# Logging         : %s | mode=%s | interval=%lu ms\n",
                logEnabled ? "ON" : "OFF", logModeNama(), (unsigned long)logIntervalMs);
  Serial.printf("# Bacaan terkini  : AO=%d (%lu mV) | DO=%s | api=%d | buzzer=%s (%u Hz, hold_rem=%lu ms)\n",
                lastAoRaw, (unsigned long)lastAoMv,
                lastDoLevel == LOW ? "LOW" : "HIGH",
                flameApi ? 1 : 0, buzzerStateLabel(), buzzerFreq, (unsigned long)sisaHoldMs(now));
  Serial.println("# ------------------------------");
}

static void cetakBantuan() {
  Serial.println("# ============= MENU DEBUG KY-026 + BUZZER =============");
  Serial.println("# h / help              : Tampilkan menu bantuan");
  Serial.println("# s / status            : Tampilkan pin, konfigurasi & bacaan terkini");
  Serial.println("# log <on|off> / p      : Mulai / jeda logging berkala");
  Serial.println("# r / once              : Ambil 1 baris sampel data seketika");
  Serial.println("# interval <ms>         : Ubah interval log (100..10000 ms, default 500)");
  Serial.println("# mode <csv|table|change> : Pilih format log (default: csv)");
  Serial.println("# buz <auto|beep|siren|on|off|sweep> : Kontrol / uji buzzer pasif");
  Serial.println("# hold <ms>             : Ubah durasi hold sirine (0..30000 ms, default 3000)");
  Serial.println("# activelow <0|1>       : Ubah level diam buzzer (0=NPN LOW, 1=PNP HIGH)");
  Serial.println("# doactivelow <0|1>     : Polaritas DO KY-026 (0=aktif HIGH/PULLDOWN default, 1=aktif LOW/PULLUP)");
  Serial.println("# header                : Cetak ulang baris header log");
  Serial.println("# reset_seq             : Reset nomor urut (seq) ke 0");
  Serial.println("# ======================================================");
}

static void ujiSweepBuzzer() {
  const unsigned int freqs[] = {1000, 1800, 2400, 2600, 3000};
  Serial.println("# [BUZ] Memulai sapuan frekuensi (1000, 1800, 2400, 2600, 3000 Hz)...");
  for (size_t i = 0; i < sizeof(freqs) / sizeof(freqs[0]); i++) {
    Serial.printf("# [BUZ] Nada %u Hz...\n", freqs[i]);
    buzzerNadaSet(freqs[i]);
    delay(250);
  }
  buzzerDiam();
  Serial.println("# [BUZ] Sapuan frekuensi selesai.");
}

static void prosesPerintah(String baris) {
  baris.trim();
  if (baris.length() == 0) return;

  const int spasi = baris.indexOf(' ');
  String cmd = (spasi < 0) ? baris : baris.substring(0, spasi);
  String arg = (spasi < 0) ? "" : baris.substring(spasi + 1);
  cmd.toLowerCase();
  arg.trim();
  arg.toLowerCase();

  const uint32_t now = millis();

  if (cmd == "h" || cmd == "help" || cmd == "?") {
    cetakBantuan();
    return;
  }
  if (cmd == "s" || cmd == "status") {
    cetakStatus();
    return;
  }
  if (cmd == "p") {
    logEnabled = !logEnabled;
    Serial.printf("# [CFG] Logging: %s\n", logEnabled ? "ON" : "OFF");
    return;
  }
  if (cmd == "log") {
    if (arg == "on") logEnabled = true;
    else if (arg == "off") logEnabled = false;
    else logEnabled = !logEnabled;
    Serial.printf("# [CFG] Logging: %s\n", logEnabled ? "ON" : "OFF");
    return;
  }
  if (cmd == "r" || cmd == "once") {
    cetakBaris(now);
    return;
  }
  if (cmd == "interval") {
    const long ms = arg.toInt();
    if (ms < 100 || ms > 10000) {
      Serial.println("# [ERR] Rentang interval: 100..10000 ms (contoh: interval 500)");
      return;
    }
    logIntervalMs = (uint32_t)ms;
    Serial.printf("# [CFG] Interval log diatur ke %lu ms.\n", (unsigned long)logIntervalMs);
    return;
  }
  if (cmd == "mode") {
    if (arg == "csv") {
      logMode = LOG_CSV;
    } else if (arg == "table") {
      logMode = LOG_TABLE;
    } else if (arg == "change") {
      logMode = LOG_CHANGE;
    } else {
      Serial.println("# [USAGE] mode <csv|table|change>");
      return;
    }
    Serial.printf("# [CFG] Mode log: %s\n", logModeNama());
    cetakHeader();
    return;
  }
  if (cmd == "buz" || cmd == "buzzer") {
    if (arg == "auto") {
      buzzerMode = BUZ_AUTO;
      buzzerSirineAktif = false;
      Serial.println("# [BUZ] Mode AUTO (mengikuti deteksi api KY-026).");
    } else if (arg == "beep") {
      buzzerMode = BUZ_AUTO;
      buzzerBeepSampai = now + BUZZER_OK_MS;
      buzzerBeepAktif = true;
      Serial.printf("# [BUZ] Beep uji %u Hz selama %lu ms.\n", FREQ_BEEP, (unsigned long)BUZZER_OK_MS);
    } else if (arg == "siren") {
      buzzerMode = BUZ_MANUAL_SIREN;
      buzzerSirineAktif = false;
      manualSirenUntil = now + 3000UL;
      Serial.println("# [BUZ] Uji sirine manual 2600/1800 Hz selama 3000 ms.");
    } else if (arg == "on") {
      buzzerMode = BUZ_MANUAL_ON;
      Serial.printf("# [BUZ] Manual ON (%u Hz). Ketik 'buz off' atau 'buz auto' untuk berhenti.\n", FREQ_BEEP);
    } else if (arg == "off" || arg == "mute") {
      buzzerMode = BUZ_MANUAL_OFF;
      buzzerDiam();
      Serial.println("# [BUZ] Manual OFF (mute). Ketik 'buz auto' untuk mengaktifkan lagi.");
    } else if (arg == "sweep") {
      const BuzzerMode prev = buzzerMode;
      ujiSweepBuzzer();
      buzzerMode = prev;
      buzzerSirineAktif = false;
    } else {
      Serial.println("# [USAGE] buz <auto|beep|siren|on|off|sweep>");
    }
    return;
  }
  if (cmd == "hold") {
    const long ms = arg.toInt();
    if (arg.length() == 0 || ms < 0 || ms > 30000) {
      Serial.println("# [ERR] Rentang hold: 0..30000 ms (contoh: hold 3000)");
      return;
    }
    buzzerHoldMs = (uint32_t)ms;
    Serial.printf("# [CFG] Durasi hold sirine: %lu ms.\n", (unsigned long)buzzerHoldMs);
    return;
  }
  if (cmd == "activelow") {
    if (arg == "1" || arg == "true") {
      buzzerActiveLow = true;
    } else if (arg == "0" || arg == "false") {
      buzzerActiveLow = false;
    } else {
      Serial.println("# [USAGE] activelow <0|1>");
      return;
    }
    if (buzzerFreq == 0) buzzerDiam(); // Segera terapkan level diam baru
    Serial.printf("# [CFG] BUZZER_ACTIVE_LOW = %s (diam=%s)\n",
                  buzzerActiveLow ? "true" : "false",
                  buzzerActiveLow ? "HIGH" : "LOW");
    return;
  }
  if (cmd == "doactivelow") {
    if (arg == "1" || arg == "true") {
      flameDoActiveLow = true;
    } else if (arg == "0" || arg == "false") {
      flameDoActiveLow = false;
    } else {
      Serial.println("# [USAGE] doactivelow <0|1>");
      return;
    }
    terapkanPinFlameDo(); // PULLUP/PULLDOWN wajib ikut berubah agar kabel lepas tetap aman
    lastDoLevel = digitalRead(FLAME_DO_PIN);
    flameMentah = apiMentahDariLevel(lastDoLevel);
    flameApi = flameMentah;
    flameHitung = FLAME_DEBOUNCE;
    Serial.printf("# [CFG] DO KY-026 aktif %s (%s). Status disinkronkan: api=%d.\n",
                  flameDoActiveLow ? "LOW" : "HIGH",
                  flameDoActiveLow ? "INPUT_PULLUP" : "INPUT_PULLDOWN",
                  flameApi ? 1 : 0);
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
  buzzerDiam(); // Paksa buzzer diam sejak boot (anti arus DC saat startup)
  Serial.begin(USB_BAUD);
  delay(800);

  terapkanPinFlameDo();
  analogSetAttenuation(ADC_11db); // Rentang ADC 0..~3.3V (tidak jenuh di 1.1V)
  delay(300);                     // Tunggu tegangan KY-026 stabil setelah power-on

  // Sinkronkan kondisi awal agar tidak terjadi transisi palsu saat boot
  lastDoLevel = digitalRead(FLAME_DO_PIN);
  flameMentah = apiMentahDariLevel(lastDoLevel);
  flameApi = flameMentah;
  flameHitung = FLAME_DEBOUNCE;
  flameSampelLastMs = millis();
  lastLogMs = millis();

  Serial.println();
  Serial.println("# ================================================================");
  Serial.println("# ESP32 + KY-026 (FLAME SENSOR) + BUZZER — DEBUG & DATA PENGAMATAN");
  Serial.println("# ================================================================");
  Serial.println("# DO KY-026 default aktif HIGH (INPUT_PULLDOWN); kabel lepas = LOW = aman.");
  cetakStatus();
  cetakBantuan();
  cetakHeader();
}

void loop() {
  if (Serial.available()) {
    String baris = Serial.readStringUntil('\n');
    prosesPerintah(baris);
  }

  const uint32_t now = millis();
  const bool berubah = bacaApi(now);
  buzzerTick(now);

  if (!logEnabled) {
    delay(10);
    return;
  }

  if (logMode == LOG_CHANGE) {
    if (berubah || (now - lastLogMs >= HEARTBEAT_MS)) {
      lastLogMs = now;
      cetakBaris(now);
    }
  } else {
    if (berubah || (now - lastLogMs >= logIntervalMs)) {
      lastLogMs = now;
      cetakBaris(now);
    }
  }

  delay(10);
}
