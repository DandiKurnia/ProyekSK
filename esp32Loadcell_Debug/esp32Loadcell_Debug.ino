// ==================================================
// ESP32 + Loadcell HX711 — Program Debug, Kalibrasi & Data Pengamatan
// ==================================================
// Sketch standalone khusus Serial Monitor (115200 baud, line ending: Newline / Both NL & CR).
// Tidak memerlukan Wi-Fi atau secrets.h — fokus kalibrasi dan pengambilan data pengamatan loadcell.
//
// Referensi konfigurasi & wiring produksi: esp32Loadcell_WiFi/esp32Loadcell_WiFi.ino (FW v1.0.0)
//   Board   : ESP32 Dev Module (FQBN: esp32:esp32:esp32)
//   Library : HX711 (kompatibel dengan HX711 oleh Rob Tillaart maupun bogde)
//   Wiring  :
//     HX711 VCC      -> 3.3V / 5V (sesuai modul; pastikan level logika DT/SCK aman 3.3V bagi ESP32)
//     HX711 GND      -> GND (satu ground dengan ESP32)
//     HX711 DOUT/DT  -> GPIO19
//     HX711 SCK      -> GPIO18
//   Kalibrasi awal repo : 1109.4 raw/gram (dari data uji (853728 - 660691) / 174 g)
//
// Format log CSV default (siap salin ke tabel pengamatan):
//   seq,timestamp_ms,raw_avg,net_raw,weight_g,weight_kg,spread_g,stddev_g,stable,cal_factor
// ==================================================

#include <Arduino.h>
#include <math.h>
#include "HX711.h"

// ---------- Pin & Konstanta (sesuai esp32Loadcell_WiFi.ino) ----------
static const uint32_t USB_BAUD                   = 115200;
static const uint8_t  HX711_DOUT_PIN             = 19;      // GPIO19 <- DOUT/DT HX711
static const uint8_t  HX711_SCK_PIN              = 18;      // GPIO18 -> SCK HX711
static const float    DEFAULT_CALIBRATION_FACTOR = 1109.4f; // raw per gram (data uji repo)
static const float    ZERO_DEADBAND_G            = 3.0f;    // deadband nol firmware produksi
static const float    OCCUPIED_THRESHOLD_G       = 20.0f;   // referensi ambang produksi (prototipe)
static const float    EMPTY_THRESHOLD_G          = 10.0f;   // referensi ambang kosong produksi
static const float    STABLE_SPREAD_G            = 2.0f;    // batas rentang (max-min) agar dianggap stabil
static const float    RECOVERY_THRESHOLD_G       = 15.0f;   // batal kosong bila beban kembali
static const uint32_t OCCUPIED_CONFIRM_MS        = 1000UL;  // beban bertahan 1 dtk -> TERISI
static const uint32_t EMPTY_CONFIRM_MS           = 5000UL;  // beban rendah 5 dtk -> KOSONG terkonfirmasi

static const uint8_t  DEFAULT_SAMPLES            = 5;       // sama dengan readWeightGrams() produksi
static const uint8_t  MAX_SAMPLES                = 30;
static const uint32_t DEFAULT_LOG_MS             = 500UL;   // sama dengan PRINT_INTERVAL_MS produksi
static const uint32_t READY_TIMEOUT_MS           = 500UL;

HX711 loadCell;

// ---------- State Debug ----------
enum OutputMode { MODE_CSV, MODE_TABLE };

struct SampleStats {
  bool   ok;
  double rawAvg;
  double netRaw;
  double weightG;
  double weightKg;
  double spreadG;
  double stddevG;
  bool   stable;
};

static OutputMode outputMode    = MODE_CSV;
static bool       logEnabled    = true;
static bool       useDeadband   = false; // default OFF saat debug agar deviasi nol asli terlihat
static float      calFactor     = DEFAULT_CALIBRATION_FACTOR;
static uint8_t    sampleCount   = DEFAULT_SAMPLES;
static uint32_t   logIntervalMs = DEFAULT_LOG_MS;
static uint32_t   lastLogMs     = 0;
static uint32_t   seqNo         = 0;
static bool       hxSiap        = false;


// Mesin status kursi (mengikuti esp32Loadcell_WiFi.ino, Opsi B: tidak ada label "ABSEN")
enum SeatState { WAITING_FOR_LOAD, OCCUPIED, EMPTY_PENDING, EMPTY_CONFIRMED };
static SeatState seatState            = WAITING_FOR_LOAD;
static uint32_t  occupiedCandidateSince = 0;
static uint32_t  emptySince             = 0;
static uint32_t  stateSince             = 0;
static bool      everOccupied           = false; // waktu kosong pra-duduk tidak dihitung
static uint32_t  totalOccupiedMs        = 0;
static uint32_t  totalEmptyMs           = 0;
static uint32_t  leaveCount             = 0;     // berapa kali bangun (occupied -> empty)
static float     lastWeightG            = 0.0f;
// ---------- Pengambilan & Statistik Sampel HX711 ----------
static SampleStats ambilSampel(uint8_t n) {
  SampleStats s;
  s.ok = false;
  s.rawAvg = 0.0;
  s.netRaw = 0.0;
  s.weightG = 0.0;
  s.weightKg = 0.0;
  s.spreadG = 0.0;
  s.stddevG = 0.0;
  s.stable = false;

  if (n < 1) n = 1;
  if (n > MAX_SAMPLES) n = MAX_SAMPLES;

  double raws[MAX_SAMPLES];
  double sumRaw = 0.0;

  for (uint8_t i = 0; i < n; i++) {
    if (!loadCell.wait_ready_timeout(READY_TIMEOUT_MS)) {
      return s;
    }
    raws[i] = (double)loadCell.read();
    sumRaw += raws[i];
  }

  const double offset = (double)loadCell.get_offset();
  const double rawAvg = sumRaw / (double)n;
  const double netRaw = rawAvg - offset;
  double weightG = netRaw / (double)calFactor;

  // Hitung sebaran (max - min) dan standar deviasi per sampel dalam gram
  double minW = 0.0;
  double maxW = 0.0;
  double sumSqDiff = 0.0;
  const double meanWNoDeadband = weightG;

  for (uint8_t i = 0; i < n; i++) {
    const double wi = (raws[i] - offset) / (double)calFactor;
    if (i == 0) {
      minW = wi;
      maxW = wi;
    } else {
      if (wi < minW) minW = wi;
      if (wi > maxW) maxW = wi;
    }
    const double d = wi - meanWNoDeadband;
    sumSqDiff += d * d;
  }

  const double spreadG = (n > 1) ? (maxW - minW) : 0.0;
  const double stddevG = (n > 1) ? sqrt(sumSqDiff / (double)n) : 0.0;

  if (useDeadband && fabs(weightG) <= (double)ZERO_DEADBAND_G) {
    weightG = 0.0;
  }

  s.ok       = true;
  s.rawAvg   = rawAvg;
  s.netRaw   = netRaw;
  s.weightG  = weightG;
  s.weightKg = weightG / 1000.0;
  s.spreadG  = spreadG;
  s.stddevG  = stddevG;
  s.stable   = (n == 1) ? true : (spreadG <= (double)STABLE_SPREAD_G);
  return s;
}

// ---------- Mesin Status Kursi & Akumulasi ----------
static const char *seatStateNama() {
  switch (seatState) {
    case WAITING_FOR_LOAD: return "MENUNGGU BEBAN PERTAMA";
    case OCCUPIED:         return "TERISI";
    case EMPTY_PENDING:    return "KOSONG SEMENTARA - KONFIRMASI 5 DETIK";
    case EMPTY_CONFIRMED:  return "KOSONG (izin / bangun)";
    default:               return "STATUS TIDAK DIKETAHUI";
  }
}

static void formatDurasi(uint32_t ms, char *out, size_t len) {
  const uint32_t totalSec = ms / 1000UL;
  if (totalSec < 60) snprintf(out, len, "%lus", (unsigned long)totalSec);
  else snprintf(out, len, "%lum %lus", (unsigned long)(totalSec / 60), (unsigned long)(totalSec % 60));
}

// Satu sumber kebenaran status kursi; dipanggil tiap sampel periodik.
static void perbaruiKursi(float grams, uint32_t now) {
  lastWeightG = grams;
  switch (seatState) {
    case WAITING_FOR_LOAD:
    case EMPTY_CONFIRMED:
      if (grams >= OCCUPIED_THRESHOLD_G) {
        if (occupiedCandidateSince == 0) occupiedCandidateSince = now;
        if (now - occupiedCandidateSince >= OCCUPIED_CONFIRM_MS) {
          if (everOccupied) totalEmptyMs += now - stateSince;
          everOccupied = true;
          stateSince = now;
          seatState = OCCUPIED;
          occupiedCandidateSince = 0;
          emptySince = 0;
          Serial.println("# [EVENT] kursi terisi.");
        }
      } else {
        occupiedCandidateSince = 0;
      }
      break;
    case OCCUPIED:
      if (grams <= EMPTY_THRESHOLD_G) {
        emptySince = now;
        seatState = EMPTY_PENDING;
        Serial.println("# [EVENT] beban turun; mulai hitung 5 detik.");
      }
      break;
    case EMPTY_PENDING:
      if (grams >= RECOVERY_THRESHOLD_G) {
        seatState = OCCUPIED;
        emptySince = 0;
        Serial.println("# [EVENT] beban kembali; timer dibatalkan.");
      } else if (now - emptySince >= EMPTY_CONFIRM_MS) {
        totalOccupiedMs += emptySince - stateSince;
        leaveCount++;
        stateSince = emptySince;
        seatState = EMPTY_CONFIRMED;
        emptySince = 0;
        Serial.println("# [EVENT] KOSONG terkonfirmasi (beban rendah >= 5 detik).");
      }
      break;
  }
}

static void cetakAkumulasiKursi(uint32_t now) {
  uint32_t occMs = totalOccupiedMs;
  uint32_t empMs = totalEmptyMs;
  if (everOccupied) {
    if (seatState == OCCUPIED) occMs += now - stateSince;
    else if (seatState == EMPTY_PENDING) occMs += emptySince - stateSince;
    else if (seatState == EMPTY_CONFIRMED) empMs += now - stateSince;
  }
  char occBuf[16];
  char empBuf[16];
  formatDurasi(occMs, occBuf, sizeof(occBuf));
  formatDurasi(empMs, empBuf, sizeof(empBuf));
  Serial.printf("# Kursi: berat=%.1f g | Status: %s", (double)lastWeightG, seatStateNama());
  if (seatState == EMPTY_PENDING) {
    const uint32_t elapsed = now - emptySince;
    const uint32_t remaining = elapsed >= EMPTY_CONFIRM_MS ? 0 : EMPTY_CONFIRM_MS - elapsed;
    Serial.printf(" | sisa %.1f dtk", remaining / 1000.0);
  }
  Serial.printf(" | Duduk: %s | Kosong: %s | Bangun: %lux\n",
                occBuf, empBuf, (unsigned long)leaveCount);
}

// ---------- Output Pengamatan ----------
static void cetakHeader() {
  if (outputMode == MODE_CSV) {
    Serial.println("seq,timestamp_ms,raw_avg,net_raw,weight_g,weight_kg,spread_g,stddev_g,stable,cal_factor");
  } else {
    Serial.println("+-----+------------+------------+------------+-----------+-----------+----------+----------+--------+------------+");
    Serial.println("| Seq | Time (ms)  | Raw Avg    | Net Raw    | Weight(g) | Weight(kg)| Spread(g)| StdDev(g)| Stabil | Cal Factor |");
    Serial.println("+-----+------------+------------+------------+-----------+-----------+----------+----------+--------+------------+");
  }
}

static void cetakBaris(const SampleStats &s) {
  seqNo++;
  const uint32_t ts = millis();
  if (outputMode == MODE_CSV) {
    Serial.printf("%lu,%lu,%.1f,%.1f,%.2f,%.4f,%.2f,%.2f,%s,%.2f\n",
                  (unsigned long)seqNo,
                  (unsigned long)ts,
                  s.rawAvg,
                  s.netRaw,
                  s.weightG,
                  s.weightKg,
                  s.spreadG,
                  s.stddevG,
                  s.stable ? "STABIL" : "FLUKT",
                  (double)calFactor);
  } else {
    Serial.printf("| %3lu | %10lu | %10.1f | %10.1f | %9.2f | %9.4f | %8.2f | %8.2f | %-6s | %10.2f |\n",
                  (unsigned long)seqNo,
                  (unsigned long)ts,
                  s.rawAvg,
                  s.netRaw,
                  s.weightG,
                  s.weightKg,
                  s.spreadG,
                  s.stddevG,
                  s.stable ? "STABIL" : "FLUKT",
                  (double)calFactor);
  }
}

// ---------- Tare & Kalibrasi ----------
static bool terapkanCalFactor(float faktorBaru) {
  if (fabsf(faktorBaru) < 0.001f) {
    Serial.println("# [ERR] Calibration factor tidak boleh 0.");
    return false;
  }
  calFactor = faktorBaru;
  loadCell.set_scale(calFactor);
  Serial.printf("# [CAL] cal_factor = %.2f (raw/gram)\n", (double)calFactor);
  return true;
}

static void jalankanTare(uint8_t n = 20) {
  Serial.printf("# [TARE] Pastikan load cell KOSONG. Mengambil %u sampel...\n", n);
  if (!loadCell.wait_ready_timeout(1000)) {
    Serial.println("# [ERR] HX711 tidak siap saat tare. Cek wiring DOUT/SCK/VCC/GND.");
    hxSiap = false;
    return;
  }
  loadCell.tare(n);
  hxSiap = true;
  Serial.printf("# [TARE] Selesai. Offset baru = %ld\n", (long)loadCell.get_offset());
}

static void jalankanKalibrasiBeban(float beratAcuanG) {
  if (beratAcuanG <= 0.0f) {
    Serial.println("# [ERR] Berat acuan harus > 0 gram (contoh: cal 174 atau cal 500).");
    return;
  }
  Serial.printf("# [CAL] Mengukur beban acuan %.2f g (20 sampel)... jangan digoyangkan.\n", (double)beratAcuanG);
  const SampleStats s = ambilSampel(20);
  if (!s.ok) {
    Serial.println("# [ERR] HX711 tidak merespons saat kalibrasi.");
    return;
  }
  if (fabs(s.netRaw) < 10.0) {
    Serial.println("# [ERR] Perubahan raw terlalu kecil (< 10). Pastikan beban sudah diletakkan & sudah tare.");
    return;
  }
  const float faktorBaru = (float)(s.netRaw / (double)beratAcuanG);
  Serial.printf("# [CAL] raw_avg=%.1f | offset=%ld | net_raw=%.1f | berat_acuan=%.2f g\n",
                s.rawAvg, (long)loadCell.get_offset(), s.netRaw, (double)beratAcuanG);
  terapkanCalFactor(faktorBaru);
  Serial.printf("# [CAL] Salin ke firmware produksi: const float CALIBRATION_FACTOR = %.2ff;\n",
                (double)calFactor);
}

static void jalankanBurst(uint8_t jumlah) {
  if (jumlah < 1 || jumlah > 50) {
    Serial.println("# [ERR] Rentang burst: 1..50 baris (contoh: burst 10).");
    return;
  }
  Serial.printf("# [BURST] Mengambil %u baris pengamatan (masing-masing rata-rata %u sampel)...\n",
                jumlah, sampleCount);
  cetakHeader();

  double sumG = 0.0;
  double minG = 0.0;
  double maxG = 0.0;
  double vals[50];
  uint8_t sukses = 0;

  for (uint8_t i = 0; i < jumlah; i++) {
    const SampleStats s = ambilSampel(sampleCount);
    if (!s.ok) {
      Serial.println("# [ERR] HX711 timeout di tengah burst.");
      break;
    }
    cetakBaris(s);
    vals[sukses] = s.weightG;
    sumG += s.weightG;
    if (sukses == 0) {
      minG = s.weightG;
      maxG = s.weightG;
    } else {
      if (s.weightG < minG) minG = s.weightG;
      if (s.weightG > maxG) maxG = s.weightG;
    }
    sukses++;
  }

  if (sukses > 0) {
    const double meanG = sumG / (double)sukses;
    double sumSq = 0.0;
    for (uint8_t i = 0; i < sukses; i++) {
      const double d = vals[i] - meanG;
      sumSq += d * d;
    }
    const double sdG = sqrt(sumSq / (double)sukses);
    Serial.printf("# [BURST SUMMARY] n=%u | mean=%.2f g (%.4f kg) | min=%.2f g | max=%.2f g | spread=%.2f g | stddev=%.2f g\n",
                  sukses, meanG, meanG / 1000.0, minG, maxG, maxG - minG, sdG);
  }
}

// ---------- Status & Bantuan ----------
static void cetakStatus() {
  Serial.println("# --- STATUS LOADCELL HX711 ---");
  Serial.printf("# Pin HX711        : DOUT=GPIO%u, SCK=GPIO%u\n", HX711_DOUT_PIN, HX711_SCK_PIN);
  Serial.printf("# Status sensor    : %s\n", hxSiap ? "SIAP" : "BELUM SIAP / TIMEOUT");
  Serial.printf("# Offset (tare)    : %ld\n", (long)loadCell.get_offset());
  Serial.printf("# Cal factor       : %.2f raw/g (default repo: %.2f)\n",
                (double)calFactor, (double)DEFAULT_CALIBRATION_FACTOR);
  Serial.printf("# Sampel / bacaan  : %u | interval=%lu ms | deadband=%.1f g (%s)\n",
                sampleCount, (unsigned long)logIntervalMs, (double)ZERO_DEADBAND_G,
                useDeadband ? "ON" : "OFF");
  Serial.printf("# Ambang produksi  : occupied>=%.1f g | empty<=%.1f g | pulih>=%.1f g | konfirmasi: duduk %.0f dtk, kosong %.0f dtk\n",
                (double)OCCUPIED_THRESHOLD_G, (double)EMPTY_THRESHOLD_G, (double)RECOVERY_THRESHOLD_G,
                OCCUPIED_CONFIRM_MS / 1000.0, EMPTY_CONFIRM_MS / 1000.0);
  Serial.printf("# Logging          : %s | mode=%s\n",
                logEnabled ? "ON" : "OFF", outputMode == MODE_CSV ? "CSV" : "TABLE");
  cetakAkumulasiKursi(millis());
  Serial.println("# -----------------------------");
}

static void cetakBantuan() {
  Serial.println("# =========== MENU DEBUG LOADCELL HX711 ===========");
  Serial.println("# h / help            : Tampilkan menu bantuan");
  Serial.println("# s / status          : Tampilkan pin, offset, cal_factor & konfigurasi");
  Serial.println("# t / tare            : Nolkan timbangan (tare 20 sampel saat kosong)");
  Serial.println("# cal <gram>          : Kalibrasi otomatis dengan beban acuan (mis. 'cal 174')");
  Serial.println("# f <nilai>           : Set cal_factor manual (mis. 'f 1109.4' atau 'f -1109.4')");
  Serial.println("# + / - / ++ / --     : Fine-tune cal_factor (+1 / -1 / +10 / -10)");
  Serial.println("# inv / flip          : Balik tanda cal_factor (+/-) jika berat negatif");
  Serial.println("# samples <1..30>     : Ubah jumlah sampel rata-rata (default: 5)");
  Serial.println("# interval <ms>       : Ubah interval log (200..10000 ms, default: 500)");
  Serial.println("# deadband <0|1>      : Aktif/nonaktifkan zero deadband 3.0 g (default: 0)");
  Serial.println("# log <on|off> / p    : Mulai / jeda logging berkala");
  Serial.println("# r / once            : Ambil 1 baris sampel seketika");
  Serial.println("# burst <1..50>       : Ambil N baris beruntun + ringkasan mean/min/max/stddev");
  Serial.println("# (status kursi)      : Ringkasan Duduk | Kosong | Bangun: Nx dicetak tiap log; kosong dikonfirmasi 5 dtk");
  Serial.println("# mode <csv|table>    : Pilih format log (default: csv)");
  Serial.println("# header              : Cetak ulang baris header log");
  Serial.println("# reset_seq           : Reset nomor urut (seq) ke 0");
  Serial.println("# =================================================");
}

static void prosesPerintah(String baris) {
  baris.trim();
  if (baris.length() == 0) return;

  // Fine-tune cepat tanpa argumen
  if (baris == "+")  { terapkanCalFactor(calFactor + 1.0f);  return; }
  if (baris == "-")  { terapkanCalFactor(calFactor - 1.0f);  return; }
  if (baris == "++") { terapkanCalFactor(calFactor + 10.0f); return; }
  if (baris == "--") { terapkanCalFactor(calFactor - 10.0f); return; }

  const int spasi = baris.indexOf(' ');
  String cmd = (spasi < 0) ? baris : baris.substring(0, spasi);
  String arg = (spasi < 0) ? "" : baris.substring(spasi + 1);
  cmd.toLowerCase();
  arg.trim();

  if (cmd == "h" || cmd == "help" || cmd == "?") {
    cetakBantuan();
    return;
  }
  if (cmd == "s" || cmd == "status") {
    cetakStatus();
    return;
  }
  if (cmd == "t" || cmd == "tare") {
    jalankanTare(20);
    return;
  }
  if (cmd == "cal" || cmd == "calibrate") {
    if (arg.length() == 0) {
      Serial.println("# [USAGE] cal <berat_gram> (contoh: cal 174)");
      return;
    }
    jalankanKalibrasiBeban(arg.toFloat());
    return;
  }
  if (cmd == "f" || cmd == "factor" || cmd == "scale") {
    if (arg.length() == 0) {
      Serial.println("# [USAGE] f <cal_factor> (contoh: f 1109.4)");
      return;
    }
    terapkanCalFactor(arg.toFloat());
    return;
  }
  if (cmd == "inv" || cmd == "flip") {
    terapkanCalFactor(-calFactor);
    return;
  }
  if (cmd == "samples") {
    const long n = arg.toInt();
    if (n < 1 || n > MAX_SAMPLES) {
      Serial.printf("# [ERR] Rentang samples: 1..%u (contoh: samples 5)\n", MAX_SAMPLES);
      return;
    }
    sampleCount = (uint8_t)n;
    Serial.printf("# [CFG] Jumlah sampel per pembacaan: %u\n", sampleCount);
    return;
  }
  if (cmd == "interval") {
    const long ms = arg.toInt();
    if (ms < 200 || ms > 10000) {
      Serial.println("# [ERR] Rentang interval: 200..10000 ms (contoh: interval 500)");
      return;
    }
    logIntervalMs = (uint32_t)ms;
    Serial.printf("# [CFG] Interval log: %lu ms\n", (unsigned long)logIntervalMs);
    return;
  }
  if (cmd == "deadband") {
    arg.toLowerCase();
    if (arg == "1" || arg == "on" || arg == "true") {
      useDeadband = true;
    } else if (arg == "0" || arg == "off" || arg == "false") {
      useDeadband = false;
    } else {
      Serial.println("# [USAGE] deadband <0|1>");
      return;
    }
    Serial.printf("# [CFG] Zero deadband (%.1f g): %s\n", (double)ZERO_DEADBAND_G, useDeadband ? "ON" : "OFF");
    return;
  }
  if (cmd == "p") {
    logEnabled = !logEnabled;
    Serial.printf("# [CFG] Logging: %s\n", logEnabled ? "ON" : "OFF");
    return;
  }
  if (cmd == "log") {
    arg.toLowerCase();
    if (arg == "on") logEnabled = true;
    else if (arg == "off") logEnabled = false;
    else logEnabled = !logEnabled;
    Serial.printf("# [CFG] Logging: %s\n", logEnabled ? "ON" : "OFF");
    return;
  }
  if (cmd == "r" || cmd == "once") {
    const SampleStats s = ambilSampel(sampleCount);
    if (!s.ok) {
      Serial.println("# [ERR] HX711 tidak siap / timeout.");
      hxSiap = false;
    } else {
      hxSiap = true;
      cetakBaris(s);
      perbaruiKursi((float)s.weightG, millis());
      cetakAkumulasiKursi(millis());
    }
    return;
  }
  if (cmd == "burst") {
    const long n = arg.length() == 0 ? 10 : arg.toInt();
    jalankanBurst((uint8_t)n);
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

  Serial.println();
  Serial.println("# ========================================================");
  Serial.println("# ESP32 + LOADCELL HX711 — DEBUG, KALIBRASI & PENGAMATAN");
  Serial.println("# ========================================================");
  Serial.println("# Pastikan load cell KOSONG saat startup untuk tare awal.");

  loadCell.begin(HX711_DOUT_PIN, HX711_SCK_PIN);
  loadCell.set_scale(calFactor);

  // Tunggu HX711 maks 5 detik saat boot; jika belum terpasang tetap lanjut agar bisa didiagnosis
  uint8_t coba = 0;
  while (!loadCell.wait_ready_timeout(1000) && coba < 5) {
    coba++;
    Serial.printf("# [INIT] HX711 belum terbaca (%u/5). Periksa VCC, GND, DT=GPIO%u, SCK=GPIO%u.\n",
                  coba, HX711_DOUT_PIN, HX711_SCK_PIN);
  }

  if (loadCell.wait_ready_timeout(500)) {
    hxSiap = true;
    Serial.println("# [INIT] HX711 terdeteksi. Menunggu sinyal stabil (1.5 dtk)...");
    delay(1500);
    jalankanTare(20);
  } else {
    hxSiap = false;
    Serial.println("# [INIT] HX711 belum merespons. Periksa kabel lalu ketik 't' untuk tare ulang.");
  }

  cetakStatus();
  cetakBantuan();
  cetakHeader();
  lastLogMs = millis();
}

void loop() {
  if (Serial.available()) {
    String baris = Serial.readStringUntil('\n');
    prosesPerintah(baris);
    return;
  }

  if (!logEnabled) {
    delay(20);
    return;
  }

  const uint32_t now = millis();
  if (now - lastLogMs < logIntervalMs) {
    delay(10);
    return;
  }
  lastLogMs = now;

  const SampleStats s = ambilSampel(sampleCount);
  if (!s.ok) {
    hxSiap = false;
    Serial.printf("# [ERR] t=%lu ms | HX711 tidak siap / tidak terbaca (DT=GPIO%u, SCK=GPIO%u).\n",
                  (unsigned long)now, HX711_DOUT_PIN, HX711_SCK_PIN);
    return;
  }

  hxSiap = true;
  cetakBaris(s);
  perbaruiKursi((float)s.weightG, millis());
  cetakAkumulasiKursi(millis());
}
