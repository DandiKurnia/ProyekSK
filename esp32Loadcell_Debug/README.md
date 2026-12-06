# Debug Loadcell HX711 — `esp32Loadcell_Debug.ino`

Program standalone Serial Monitor untuk debugging, kalibrasi, dan pengambilan data pengamatan sensor **Loadcell + HX711** pada **ESP32** (tanpa Wi-Fi dan tanpa `secrets.h`).

## 1. Konfigurasi & Wiring

Mengikuti mapping pin dan parameter firmware produksi [`esp32Loadcell_WiFi/esp32Loadcell_WiFi.ino`](../esp32Loadcell_WiFi/esp32Loadcell_WiFi.ino):

| Parameter / Sinyal | Nilai / GPIO | Keterangan |
|---|---|---|
| Board | ESP32 Dev Module | FQBN `esp32:esp32:esp32` |
| Serial Monitor | `115200` baud | Line ending: `Newline` atau `Both NL & CR` |
| HX711 DOUT / DT | `GPIO19` | Data keluar modul ADC HX711 |
| HX711 SCK | `GPIO18` | Clock ke HX711 |
| HX711 VCC / GND | `3.3V` (atau `5V` sesuai modul) / `GND` | Pastikan level logika DT/SCK aman `3.3V` untuk ESP32; ground bersama |
| Faktor Kalibrasi Default | `1109.4` raw/gram | Data uji repo: `(853728 - 660691) / 174 ≈ 1109.4` |
| Library | `HX711` | `#include "HX711.h"` (kompatibel dengan library Rob Tillaart maupun bogde) |

## 2. Perintah Serial Monitor

| Perintah | Fungsi |
|---|---|
| `h` / `help` | Tampilkan daftar perintah |
| `s` / `status` | Tampilkan pin, offset tare, `cal_factor`, jumlah sampel, ambang referensi, dan ringkasan status kursi |
| `t` / `tare` | Nolkan timbangan (`tare(20)`) saat load cell kosong |
| `cal <gram>` | Kalibrasi otomatis dengan beban acuan diketahui (mis. `cal 174` atau `cal 500`) |
| `f <nilai>` | Set `cal_factor` manual secara langsung (mis. `f 1109.4` atau `f -1109.4`) |
| `+` / `-` / `++` / `--` | Fine-tune `cal_factor` (`+1`, `-1`, `+10`, `-10`) |
| `inv` / `flip` | Balik tanda `cal_factor` bila hasil berat negatif saat dibebani |
| `samples <1..30>` | Ubah jumlah sampel rata-rata per baris (default `5`) |
| `interval <ms>` | Ubah interval log berkala (`200..10000` ms, default `500` ms) |
| `deadband <0\|1>` | Aktif/nonaktifkan zero deadband `3.0 g` (default `0` / OFF agar deviasi nol asli terlihat) |
| `log <on\|off>` / `p` | Mulai atau jeda logging berkala (default `ON`) |
| `r` / `once` | Ambil 1 baris sampel data pengamatan seketika |
| `burst <1..50>` | Ambil `N` baris beruntun dan tampilkan ringkasan `mean`, `min`, `max`, `spread`, `stddev` |
| `mode <csv\|table>` | Ubah format output (`csv` default atau `table` kolom rapi) |
| `header` | Cetak ulang header CSV/tabel |
| `reset_seq` | Reset nomor urut (`seq`) ke `0` |

## 2a. Status Kursi & Ringkasan Akumulasi (Opsi B)

Sketch menjalankan mesin status 4 fase yang sama dengan firmware produksi: `WAITING_FOR_LOAD` → `OCCUPIED` (beban `≥ 20 g` bertahan `1 dtk`) → `EMPTY_PENDING` (`≤ 10 g`) → `EMPTY_CONFIRMED` (`EMPTY_CONFIRM_MS = 5000`). Beban kembali `≥ 15 g` saat `EMPTY_PENDING` membatalkan timer.

- Fase kosong terkonfirmasi **tidak** memakai label `"ABSEN"`; teksnya **`KOSONG (izin / bangun)`**.
- Tiap log berkala mencetak ringkasan: `# Kursi: berat=... | Status: ... | Duduk: Xs | Kosong: Ys | Bangun: Nx`.
- Akumulasi waktu **baru mulai dihitung setelah kursi pertama kali diduduki** (`everOccupied`); fase `WAITING_FOR_LOAD` tidak dihitung sebagai kosong.
- `Bangun: Nx` bertambah setiap transisi `OCCUPIED` → `EMPTY_CONFIRMED`.

## 3. Langkah Cepat Kalibrasi & Pengambilan Data

1. Kosongkan beban pada load cell, ketik `t` untuk tare (nol).
2. Letakkan beban acuan yang diketahui beratnya (mis. `174` g atau `500` g), lalu ketik `cal 174` (sesuaikan gram).
3. Catat nilai `CALIBRATION_FACTOR` yang tercetak.
4. Untuk pengambilan tabel pengamatan per titik beban (mis. 0 g, 100 g, 200 g, dst.), ketik `burst 10` untuk mendapatkan 10 baris CSV beserta ringkasan statistik stabilitasnya.
5. Untuk menguji logika kursi: biarkan kosong saat boot, letakkan beban `≥ 20 g` selama `> 1 dtk` (menjadi `TERISI`), lalu angkat dan tunggu `5 dtk` sampai `KOSONG (izin / bangun)` dan `Bangun` bertambah.

## 4. Format Data Pengamatan (CSV)

```text
seq,timestamp_ms,raw_avg,net_raw,weight_g,weight_kg,spread_g,stddev_g,stable,cal_factor
1,3200,660691.0,0.0,0.00,0.0000,0.18,0.07,STABIL,1109.40
2,8700,853728.0,193037.0,174.00,0.1740,0.45,0.16,STABIL,1109.40
```
