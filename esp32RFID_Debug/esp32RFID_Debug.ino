// ==================================================
// ESP32 + RFID RC522 - Sketch Debug Mandiri (Serial Monitor)
// ==================================================
// Tujuan: uji koneksi SPI & baca UID kartu tanpa aplikasi lain.
// Board   : ESP32 (esp32:esp32:esp32)
// Library : SPI.h + MFRC522.h (tidak perlu library tambahan)
// Baud    : 115200
//
// Pinout RC522 (WAJIB VCC 3.3V, JANGAN 5V):
//   VCC      -> 3.3V
//   GND      -> GND
//   SDA/SS   -> GPIO5   (RFID_SS_PIN)
//   RST      -> GPIO27  (RFID_RST_PIN)
//   SCK      -> GPIO18  (SPI default ESP32)
//   MISO     -> GPIO19  (SPI default ESP32)
//   MOSI     -> GPIO23  (SPI default ESP32)
//
// Perintah Serial Monitor (1 huruf + Enter, besar/kecil sama):
//   v -> cek ulang VersionReg + PCD_DumpVersionToSerial()
//   r -> re-init reader (PCD_Init) lalu cek ulang koneksi
//   g -> toggle antenna gain: default 33 dB <-> maksimum 48 dB
//   d -> toggle debounce 1000 ms (ON = tahan banjir log, OFF = mentah)
//   h -> tampilkan ulang pinout & daftar perintah
// ==================================================

#include <SPI.h>
#include <MFRC522.h>
#include <ctype.h>

#define RFID_SS_PIN   5            // GPIO5  -> SDA/SS RC522
#define RFID_RST_PIN  27           // GPIO27 -> RST RC522
#define DEBOUNCE_MS   1000UL       // Jeda minimum log ulang untuk UID yang sama
#define UID_MAX_LEN   31           // Cukup untuk UID 10 byte: "AA:BB:...:JJ" + NUL

MFRC522 rfid(RFID_SS_PIN, RFID_RST_PIN); // Objek reader (SS, RST)

bool     gainMax    = false;       // false = RxGain_avg (33 dB), true = RxGain_max (48 dB)
bool     debounceOn = true;        // false = log setiap deteksi (mentah)
uint32_t readCount  = 0;           // Nomor urut bacaan yang dicetak
uint32_t lastReadAt = 0;           // millis() bacaan terakhir yang dicetak (untuk debounce)
uint32_t lastLogAt  = 0;           // millis() bacaan terakhir (untuk +dt)
bool     haveLast   = false;       // false = belum ada bacaan (dt pertama = 0)
char     lastUid[UID_MAX_LEN] = ""; // UID terakhir yang dicetak

// ---------- Output Serial ----------
void cetakPinout() {
  Serial.println(F("+---------- PINOUT RC522 -> ESP32 ----------+"));
  Serial.println(F("| VCC      -> 3.3V   (WAJIB, JANGAN 5V)     |"));
  Serial.println(F("| GND      -> GND                           |"));
  Serial.println(F("| SDA/SS   -> GPIO5                         |"));
  Serial.println(F("| RST      -> GPIO27                        |"));
  Serial.println(F("| SCK      -> GPIO18                        |"));
  Serial.println(F("| MISO     -> GPIO19                        |"));
  Serial.println(F("| MOSI     -> GPIO23                        |"));
  Serial.println(F("+-------------------------------------------+"));
}

void cetakPerintah() {
  Serial.println(F("Perintah (ketik 1 huruf + Enter):"));
  Serial.println(F("  v = cek versi register   r = re-init reader"));
  Serial.println(F("  g = toggle gain antena   d = toggle debounce 1 dtk"));
  Serial.println(F("  h = bantuan + pinout"));
}

// ---------- Format UID ----------
// Sama dengan esp32R503_Serial.ino: huruf besar, dipisah ':'.
void uidKeString(char *out, size_t outLen) {
  out[0] = '\0';
  size_t pos = 0;
  for (byte i = 0; i < rfid.uid.size && pos + 4 < outLen; i++) {
    static const char hex[] = "0123456789ABCDEF";
    out[pos++] = hex[(rfid.uid.uidByte[i] >> 4) & 0x0F];
    out[pos++] = hex[rfid.uid.uidByte[i] & 0x0F];
    if (i + 1 < rfid.uid.size) out[pos++] = ':';
  }
  out[pos] = '\0';
}

// ---------- Diagnosa Koneksi ----------
// Nilai 0x00 / 0xFF = MISO tidak terhubung / chip tidak menjawab.
// Tidak memakai while(1): user tetap bisa memperbaiki kabel lalu ketik 'r'.
bool cekReader() {
  byte v = rfid.PCD_ReadRegister(MFRC522::VersionReg);
  Serial.print(F("[CEK] VersionReg = 0x"));
  if (v < 0x10) Serial.print('0');
  Serial.println(v, HEX);
  rfid.PCD_DumpVersionToSerial();

  if (v == 0x00 || v == 0xFF) {
    Serial.println(F("[GAGAL] Reader RC522 tidak terdeteksi"));
    Serial.println(F("  Checklist:"));
    Serial.println(F("  1. VCC modul ke 3.3V (bukan 5V), GND ke GND"));
    Serial.println(F("  2. Kabel SPI: SDA/SS=5, SCK=18, MISO=19, MOSI=23, RST=27"));
    Serial.println(F("  3. Header/solder tidak lepas, kabel tidak putus"));
    Serial.println(F("  4. Setelah diperbaiki, ketik 'r' untuk re-init"));
    return false;
  }

  Serial.println(F("[OK] Reader RC522 siap. Tempelkan kartu..."));
  return true;
}

// ---------- Antenna Gain ----------
uint8_t gainKeDb(byte mask) {
  switch (mask & 0x70) {
    case MFRC522::RxGain_23dB: return 23;
    case MFRC522::RxGain_33dB: return 33;
    case MFRC522::RxGain_38dB: return 38;
    case MFRC522::RxGain_43dB: return 43;
    case MFRC522::RxGain_48dB: return 48;
    default:                   return 18;
  }
}

void terapkanGain() {
  rfid.PCD_SetAntennaGain(gainMax ? MFRC522::RxGain_max : MFRC522::RxGain_avg);
  Serial.print(F("[GAIN] "));
  Serial.print(gainMax ? F("MAKSIMUM") : F("DEFAULT"));
  Serial.print(F(" ("));
  Serial.print(gainKeDb(rfid.PCD_GetAntennaGain()));
  Serial.println(F(" dB)"));
}

// ---------- Pembacaan Kartu ----------
void bacaKartu() {
  if (!rfid.PICC_IsNewCardPresent()) return;
  if (!rfid.PICC_ReadCardSerial()) return;

  char uid[UID_MAX_LEN];
  uidKeString(uid, sizeof(uid));
  uint8_t panjang = rfid.uid.size;
  MFRC522::PICC_Type tipe = rfid.PICC_GetType(rfid.uid.sak);
  const __FlashStringHelper *namaTipe = rfid.PICC_GetTypeName(tipe);

  rfid.PICC_HaltA();          // Bebaskan kartu agar deteksi berikutnya segar
  rfid.PCD_StopCrypto1();     // Akhiri sesi kripto (tidak dipakai, tetap aman)

  uint32_t now = millis();
  if (debounceOn && strcmp(uid, lastUid) == 0 && (now - lastReadAt) < DEBOUNCE_MS) return;

  uint32_t dt = haveLast ? (now - lastLogAt) : 0;
  readCount++;
  Serial.print(F("[#"));
  Serial.print(readCount);
  Serial.print(F(" | "));
  Serial.print(now);
  Serial.print(F(" ms | +"));
  Serial.print(dt);
  Serial.print(F(" ms] UID: "));
  Serial.print(uid);
  Serial.print(F(" ("));
  Serial.print(panjang);
  Serial.print(F("B) | Tipe: "));
  Serial.println(namaTipe);

  strcpy(lastUid, uid);
  lastReadAt = now;
  lastLogAt  = now;
  haveLast   = true;
}

// ---------- Perintah Serial ----------
void prosesPerintah(char c) {
  switch (tolower((unsigned char)c)) {
    case 'v':
      Serial.println(F("--- cek versi (v) ---"));
      cekReader();
      break;
    case 'r':
      Serial.println(F("--- re-init reader (r) ---"));
      rfid.PCD_Init();
      cekReader();
      if (gainMax) terapkanGain(); // PCD_Init mereset RFCfgReg ke gain default
      break;
    case 'g':
      gainMax = !gainMax;
      terapkanGain();
      break;
    case 'd':
      debounceOn = !debounceOn;
      Serial.print(F("[DEBOUNCE] "));
      Serial.println(debounceOn ? F("ON (1000 ms per UID)") : F("OFF (bacaan mentah)"));
      break;
    case 'h':
      cetakPinout();
      cetakPerintah();
      break;
    default:
      Serial.print(F("[?] Perintah tidak dikenal: '"));
      Serial.print(c);
      Serial.println(F("' (ketik h)"));
      break;
  }
}

void bacaSerial() {
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == '\r' || c == '\n' || c == ' ' || c == '\t') continue;
    prosesPerintah(c);
  }
}

// ---------- Setup & Loop ----------
void setup() {
  Serial.begin(115200);
  delay(300); // Beri waktu Serial Monitor tersambung

  Serial.println();
  Serial.println(F("=================================================="));
  Serial.println(F(" ESP32 + RC522 - Debug Reader RFID (Serial Monitor)"));
  Serial.println(F(" Baud 115200 | board esp32:esp32:esp32"));
  Serial.println(F("=================================================="));
  cetakPinout();
  cetakPerintah();
  Serial.println(F("--------------------------------------------------"));

  SPI.begin();
  rfid.PCD_Init();
  cekReader();
  terapkanGain();
}

void loop() {
  bacaSerial();
  bacaKartu();
}
