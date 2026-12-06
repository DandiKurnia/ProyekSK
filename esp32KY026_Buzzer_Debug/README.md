# Debug KY-026 + Buzzer — `esp32KY026_Buzzer_Debug.ino`

Program standalone Serial Monitor untuk debugging dan pengambilan data pengamatan sensor api **KY-026** (digital `DO` + analog `AO`) beserta **buzzer pasif 3-pin** pada **ESP32**.

## 1. Konfigurasi & Wiring

Mengikuti mapping pin dan logika firmware produksi [`esp32R503_Serial/esp32R503_Serial.ino`](../esp32R503_Serial/esp32R503_Serial.ino) (FW v1.5):

| Parameter / Sinyal | Nilai / GPIO | Keterangan |
|---|---|---|
| Board | ESP32 Dev Module | FQBN `esp32:esp32:esp32` (Core ESP32 3.x untuk API LEDC) |
| Serial Monitor | `115200` baud | Line ending: `Newline` atau `Both NL & CR` |
| KY-026 VCC / GND | `3.3V` / `GND` | **Wajib 3.3V** (jangan 5V agar aman bagi pin GPIO ESP32) |
| KY-026 DO | `GPIO13` | `INPUT_PULLDOWN`, **aktif HIGH** (`HIGH` = api terdeteksi), debounce 3×50 ms (~150 ms). Varian modul aktif LOW: `doactivelow 1` → otomatis `INPUT_PULLUP` |
| KY-026 AO | `GPIO34` | ADC1 input-only, atenuasi `ADC_11db`, rentang `0..4095` |
| Buzzer VCC / GND | `3.3V` / `GND` | Modul buzzer pasif 3-pin ber-transistor |
| Buzzer SIG / I/O | `GPIO25` | PWM LEDC 10-bit (sirine `2600/1800 Hz` tiap `250 ms` + hold `3000 ms`), default `BUZZER_ACTIVE_LOW = false` (NPN; diam = `LOW`) |
| Library | *Tidak ada* | Hanya memakai core Arduino ESP32 |

## 2. Perintah Serial Monitor

| Perintah | Fungsi |
|---|---|
| `h` / `help` | Tampilkan daftar perintah |
| `s` / `status` | Tampilkan konfigurasi pin, debounce/hold, dan pembacaan terkini |
| `log <on\|off>` / `p` | Mulai atau jeda pencetakan log berkala (default `ON`) |
| `r` / `once` | Ambil 1 baris sampel data pengamatan seketika |
| `interval <ms>` | Ubah interval log berkala (`100..10000` ms, default `500` ms) |
| `mode <csv\|table\|change>` | `csv` (default), `table` (kolom rapi), atau `change` (cetak saat status berubah + heartbeat 10 dtk) |
| `buz <auto\|beep\|siren\|on\|off\|sweep>` | Uji buzzer: `auto` (ikut sensor api), `beep` (2400 Hz / 120 ms), `siren` (3 dtk), `on`, `off` (mute), `sweep` (sapuan frekuensi) |
| `hold <ms>` | Ubah durasi hold sirine setelah api hilang (`0..30000` ms, default `3000` ms) |
| `activelow <0\|1>` | Ubah level diam buzzer saat runtime (`0` = NPN/LOW, `1` = PNP/HIGH jika modul terasa panas/berdengung saat diam) |
| `doactivelow <0\|1>` | Ubah polaritas DO KY-026 (`0` = aktif HIGH/`INPUT_PULLDOWN` default, `1` = aktif LOW/`INPUT_PULLUP`); `pinMode` langsung diterapkan ulang |
| `header` | Cetak ulang header CSV/tabel |
| `reset_seq` | Reset nomor urut (`seq`) ke `0` |

## 3. Format Data Pengamatan (CSV)

```text
seq,timestamp_ms,ao_raw,ao_mv,do_pin,flame_raw,flame_debounced,buzzer_state,buzzer_freq_hz,hold_rem_ms
1,1500,3980,3120,0,0,0,IDLE,0,0
2,2150,842,675,1,1,1,ALARM_FIRE,2600,0
3,4650,3910,3080,0,0,0,ALARM_HOLD,1800,2500
```

`do_pin` = level mentah `digitalRead(GPIO13)`. Dengan default **aktif HIGH**, api ⇒ `do_pin=1`, aman ⇒ `do_pin=0`. Saat api, `AO` turun ke kisaran `≤ 241`; saat aman `AO ≥ 3015`.

Event perubahan status (`FLAME_ON`, `FLAME_OFF`, `HOLD_END`) dicetak dengan awalan `# [EVENT]` agar mudah ditelusuri tanpa merusak kolom CSV.
