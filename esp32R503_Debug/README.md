# Debug Sensor R503 — `esp32R503_Debug.ino`

Program standalone Serial Monitor untuk debugging dan pengambilan data pengamatan sensor sidik jari **R503** pada **ESP32** (terpisah dari LCD, RFID, KY-026, buzzer, dan bridge Python).

## 1. Konfigurasi & Wiring

Mengikuti mapping pin firmware produksi [`esp32R503_Serial/esp32R503_Serial.ino`](../esp32R503_Serial/esp32R503_Serial.ino):

| Parameter / Sinyal | Nilai / GPIO | Keterangan |
|---|---|---|
| Board | ESP32 Dev Module | FQBN `esp32:esp32:esp32` |
| Serial Monitor | `115200` baud | Line ending: `Newline` atau `Both NL & CR` |
| UART2 R503 | `57600` bps (`8N1`) | Baud bawaan sensor R503 |
| R503 VCC / GND | `3.3V` / `GND` | **Wajib 3.3V** |
| R503 TX (Kuning) | `GPIO16` (RX2) | Masuk ke UART2 RX ESP32 |
| R503 RX (Hijau) | `GPIO17` (TX2) | Keluar dari UART2 TX ESP32 |
| R503 Wakeup (Biru) | `GPIO4` (`INPUT`) | Opsional (status pin ikut dicatat di log) |
| Library | `Adafruit Fingerprint Sensor Library` | `#include <Adafruit_Fingerprint.h>` |

## 2. Perintah Serial Monitor

| Perintah | Fungsi |
|---|---|
| `h` / `help` | Tampilkan daftar perintah |
| `s` / `status` | Tampilkan hasil handshake, parameter internal sensor (`capacity`, `security_level`, `packet_len`, `baud_rate`), dan jumlah template |
| `auto` / `scan` | Toggle mode pindai otomatis (`ON` / `OFF`, default `ON`) |
| `r` / `once` | Pindai 1 kali (menunggu jari maks 15 detik) |
| `e <id>` / `enroll <id>` | Daftarkan jari ke slot `1..200` (2× tempel) |
| `d <id>` / `delete <id>` | Hapus 1 template pada slot `1..200` |
| `c` / `clear` | Hapus semua template (meminta konfirmasi `CLEAR YES`) |
| `led <biru\|ungu\|merah\|mati\|test>` | Uji cincin LED R503 |
| `mode <csv\|table>` | Ubah format output log (`csv` default untuk salin ke tabel, `table` untuk tampilan kolom rapi) |
| `header` | Cetak ulang baris header CSV/tabel |
| `reset_seq` | Reset nomor urut percobaan (`seq`) ke `0` |
| `reinit` | Ulangi inisialisasi UART2 & handshake sensor |

## 3. Format Data Pengamatan (CSV)

Baris informasi diawali `#` sehingga baris data CSV mudah disaring atau disalin ke Excel/Spreadsheet:

```text
seq,timestamp_ms,event,status,finger_id,confidence,img_ms,tz_ms,search_ms,total_ms,wakeup_pin,err_code
1,14250,SCAN,MATCH,1,164,42,118,21,181,1,0x00
2,21090,SCAN,NOMATCH,-1,0,39,115,19,173,1,0x09
```

- `img_ms`: waktu ambil citra (`getImage`), `tz_ms`: waktu ekstraksi minutiae (`image2Tz`), `search_ms`: waktu pencocokan 1:N (`fingerSearch`) atau simpan enroll, `total_ms`: total waktu respons (ms).
