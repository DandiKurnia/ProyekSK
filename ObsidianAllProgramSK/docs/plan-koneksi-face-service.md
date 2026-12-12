# Rencana Koneksi Next.js (Server) ↔ FastAPI Face-Service (PC Kelas)

> **Rancangan** (2026-12-12). Belum diimplementasikan. Keputusan opsi menunggu jawaban: apakah PC kelas satu jaringan dengan server `10.250.100.x`, dan apakah Tailscale boleh dipasang di keduanya.

## 1. Kondisi Sekarang

- Next.js berjalan sebagai container `ghcr.io/dandikurnia/proyeksk-web` di server `srvdkr01`, dipublikasikan lewat Cloudflare Tunnel → Nginx Proxy Manager → `aici.tekkom2023.my.id`.
- FastAPI (`apps/face-service/server.py`) tetap di PC kelas, karena memegang R503/RFID via USB serial dan `embeddings_yunet.npz` lokal (vektor wajah tidak boleh ke cloud).
- Browser **tidak** memanggil FastAPI langsung. Semua panggilan berjalan server-ke-server: 13 Route Handler Next.js (`/api/attendance`, `/api/face/*`, `/api/fingerprint/*`, `/api/rfid/*`, `/api/students`) memakai `FACE_SERVICE_URL` (default `http://127.0.0.1:8000`).
- Dari dalam container di server, `127.0.0.1:8000` tidak menjangkau PC kelas, jadi fitur wajah, sidik jari, dan RFID belum jalan di produksi.
- **Celah:** FastAPI tidak punya autentikasi. CORS hanya mengatur browser dan tidak melindungi panggilan langsung. Siapa pun yang menjangkau port `8000` bisa memanggil `/enroll`, `DELETE /enroll/{id}`, dan `/fingerprint/*`.

## 2. Opsi Jalur Jaringan

| | Cara | Cocok bila | Catatan |
|---|---|---|---|
| **A. Tailscale** (rekomendasi) | Tailscale di PC kelas + server; `FACE_SERVICE_URL=http://pc-kelas:8000` (MagicDNS) | PC kelas dan server beda jaringan, atau port tidak boleh dibuka | Terenkripsi, tidak publik, bisa dibatasi ACL: hanya server → `pc-kelas:8000` |
| B. LAN langsung | `FACE_SERVICE_URL=http://<IP-PC-kelas>:8000` | PC kelas satu subnet dengan `10.250.100.x` | Paling sederhana; Windows Firewall di PC kelas membatasi port 8000 hanya untuk IP server |
| C. Cloudflare Tunnel kedua | `cloudflared` di PC kelas → `face.tekkom2023.my.id` + Cloudflare Access service token | Tailscale tidak diizinkan | Endpoint publik (dilindungi Access), tiap frame wajah lewat Cloudflare, latensi tertinggi |

**Tidak disarankan:** membalik arsitektur jadi browser kiosk memanggil `localhost:8000` lalu mengirim hasil ke Next.js. Cara itu memindahkan keputusan 2FA anti-replay ke browser.

## 3. Perubahan yang Dibutuhkan (semua opsi)

1. **Shared secret.** FastAPI menolak request tanpa header `X-Face-Key` yang cocok dengan env `FACE_SERVICE_KEY`. Ke-13 route Next.js mengirim header itu lewat satu helper fetch.
2. **Bind FastAPI** ke `0.0.0.0:8000` (atau ke IP Tailscale saja), bukan `127.0.0.1`. Jalankan sebagai service Windows (NSSM / Task Scheduler) agar hidup lagi setelah reboot.
3. **Timeout + pesan error** di Next.js saat PC kelas mati: tampilkan "layanan wajah offline", bukan 500.
4. **Container ↔ Tailscale (opsi A).** Bila `tailscaled` jalan di host server, container biasanya sudah menjangkau IP `100.x` lewat routing host. Kalau tidak, pakai sidecar `tailscale/tailscale` di `compose.yml`.
5. **Env produksi baru:** `FACE_SERVICE_URL`, `FACE_SERVICE_KEY` di `.env` server (`/opt/proyeksk`) dan di PC kelas. Jangan ditulis ke vault.

## 4. Status

- Opsi jaringan: `TBD`, menunggu jawaban topologi.
- Perubahan kode §3.1–3.3: **Belum diimplementasikan**.
