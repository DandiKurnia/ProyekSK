# Rencana Koneksi Next.js (Server) ↔ FastAPI Face-Service (PC Kelas)

> **Rancangan** (2026-12-12). Perubahan kode §3.1–3.3 **aktif di `develop`, belum di-deploy**. Jalur jaringan (§2) belum dipilih: owner menyimpan Tailscale dan Cloudflare Tunnel sebagai dua opsi.

## 1. Kondisi Sekarang

- Next.js berjalan sebagai container `ghcr.io/dandikurnia/proyeksk-web` di server `srvdkr01`, dipublikasikan lewat Cloudflare Tunnel → Nginx Proxy Manager → `aici.tekkom2023.my.id`.
- FastAPI (`apps/face-service/server.py`) tetap di PC kelas, karena memegang R503/RFID via USB serial dan `embeddings_yunet.npz` lokal (vektor wajah tidak boleh ke cloud). `main.py` hanya mode uji keyboard OpenCV, bukan server.
- Browser **tidak** memanggil FastAPI langsung. Semua panggilan berjalan server-ke-server: Route Handler Next.js (`/api/attendance`, `/api/face/*`, `/api/fingerprint/*`, `/api/rfid/*`, `/api/students`) memanggil `FACE_SERVICE_URL` lewat satu helper `apps/web/src/lib/face-service.ts`.
- Dari dalam container di server, `127.0.0.1:8000` tidak menjangkau PC kelas, jadi fitur wajah, sidik jari, dan RFID belum jalan di produksi.
- Arah sebaliknya: `fingerprint_serial.py` di PC kelas mendorong event sensor api ke `NEXT_API_URL/api/fire/events` (default `http://127.0.0.1:3000`). Di produksi isi `NEXT_API_URL=https://aici.tekkom2023.my.id`; jalur ini lewat internet publik, tidak butuh Tailscale/Tunnel.
- **Celah tersisa (di luar §3):** `src/middleware.ts` sengaja tidak menjaga `/api/*`. Di domain publik, siapa pun bisa memanggil `/api/face/enroll`, `DELETE /api/students`, `/api/fire/events`, dst., dan Route Handler meneruskannya ke FastAPI dengan kunci yang sah. Shared secret hanya menutup akses langsung ke port FastAPI.

## 2. Opsi Jalur Jaringan

| | Cara | Cocok bila | Catatan |
|---|---|---|---|
| **A. Tailscale** | Tailscale di PC kelas + server; `FACE_SERVICE_URL=http://100.x.y.z:8000` | PC kelas dan server beda jaringan, port tidak boleh dibuka | WireGuard terenkripsi, tidak publik, dibatasi ACL: hanya server → PC kelas `tcp:8000` |
| B. LAN langsung | `FACE_SERVICE_URL=http://<IP-PC-kelas>:8000` | PC kelas satu subnet dengan `10.250.100.x` | Paling sederhana; Windows Firewall membatasi port 8000 hanya untuk IP server |
| **C. Cloudflare Tunnel kedua** | `cloudflared` di PC kelas → `https://face.tekkom2023.my.id` + Cloudflare Access service token | Tailscale tidak diizinkan | Endpoint publik dilindungi Access; tiap frame wajah lewat Cloudflare, latensi tertinggi |

**Tidak disarankan:** membalik arsitektur jadi browser kiosk memanggil `localhost:8000` lalu mengirim hasil ke Next.js. Cara itu memindahkan keputusan 2FA anti-replay ke browser.

### 2.0 Langkah bersama (A dan C)

1. Buat satu kunci acak, simpan di password manager (jangan di vault/repo):
   ```bash
   openssl rand -hex 32
   ```
2. PC kelas: jalankan FastAPI sebagai service Windows (NSSM) agar hidup lagi setelah reboot. Contoh NSSM, PowerShell admin:
   ```powershell
   nssm install face-service "C:\path\venv\Scripts\python.exe" "-m uvicorn server:app --app-dir C:\path\ProyekSK\apps\face-service"
   nssm set face-service AppEnvironmentExtra FACE_SERVICE_KEY=<kunci> UVICORN_HOST=<lihat A/C> UVICORN_PORT=8000 NEXT_API_URL=https://aici.tekkom2023.my.id
   nssm set face-service AppExit Default Restart
   nssm start face-service
   ```
   Tanpa `FACE_SERVICE_KEY`, `server.py` menolak start (`RuntimeError`). Port 8200 dilarang (masuk excluded port range Windows).
3. Server: tambah ke `/opt/proyeksk/.env` lalu recreate container:
   ```env
   FACE_SERVICE_URL=<lihat A/C>
   FACE_SERVICE_KEY=<kunci yang sama>
   ```
4. Uji dari dalam container (image alpine punya `wget`):
   ```bash
   docker exec <container> wget -qO- --header "X-Face-Key: <kunci>" <FACE_SERVICE_URL>/health
   ```
   Lalu buka `https://aici.tekkom2023.my.id/api/face/health`: `200` = tersambung, `503` = `layanan wajah offline`, `502` + "menolak X-Face-Key" = kunci beda.

### 2.A Tailscale

**PC kelas (Windows):**
1. Pasang: `winget install Tailscale.Tailscale` (atau installer dari tailscale.com/download/windows), login ke tailnet sekolah.
2. Admin console → Machines → PC kelas: rename `pc-kelas`, **Disable key expiry**, beri tag `tag:face-pc`.
3. Catat IP: `tailscale ip -4` → `100.x.y.z`.
4. Bind FastAPI: `UVICORN_HOST=0.0.0.0` (bind ke `100.x.y.z` saja gagal bila service start sebelum Tailscale tersambung saat boot).
5. Windows Firewall, izinkan port 8000 hanya dari IP Tailscale server; hapus aturan "Allow python.exe" lebar yang muncul dari prompt Windows:
   ```powershell
   New-NetFirewallRule -DisplayName "face-service 8000 dari server" -Direction Inbound -Protocol TCP -LocalPort 8000 -RemoteAddress <IP-tailscale-server> -Action Allow
   ```

**Server Linux (`srvdkr01`):**
1. Pasang dan login dengan tag:
   ```bash
   curl -fsSL https://tailscale.com/install.sh | sh
   sudo tailscale up --advertise-tags=tag:web-server
   ```
2. Admin console: **Disable key expiry** untuk server.
3. Container di bridge network Docker menjangkau `100.x` lewat routing host (NAT ke `tailscale0`). Bila tidak, pakai sidecar `tailscale/tailscale` di `compose.yml`.

**ACL (Admin console → Access controls):** policy default mengizinkan semua; ganti dengan aturan sempit. Tambahkan juga aturan untuk perangkat admin bila masih perlu akses lain.
```json
{
  "tagOwners": {
    "tag:face-pc":    ["autogroup:admin"],
    "tag:web-server": ["autogroup:admin"]
  },
  "grants": [
    { "src": ["tag:web-server"], "dst": ["tag:face-pc"], "ip": ["tcp:8000"] }
  ]
}
```

**Hasil:** `FACE_SERVICE_URL=http://100.x.y.z:8000`. Pakai IP, bukan MagicDNS `pc-kelas`: DNS di dalam container Docker biasanya tidak memakai resolver `100.100.100.100`. HTTP polos aman karena lalu lintas sudah terenkripsi WireGuard. `CF_ACCESS_*` dikosongkan.

### 2.C Cloudflare Tunnel + Access service token

**PC kelas (Windows):**
1. Pasang: `winget install --id Cloudflare.cloudflared`.
2. Zero Trust dashboard → Networks → Tunnels → Create tunnel (Cloudflared) → nama `pc-kelas-face` → jalankan perintah Windows yang ditampilkan di PowerShell admin: `cloudflared.exe service install <TOKEN>` (terpasang sebagai service Windows).
3. Tab Public hostname: `face.tekkom2023.my.id` → Service `HTTP` → `localhost:8000`.
4. Bind FastAPI: biarkan default `UVICORN_HOST=127.0.0.1`. `cloudflared` tersambung keluar, jadi PC kelas tidak membuka port masuk sama sekali.

**Cloudflare Access:**
1. Zero Trust → Access → Service auth → Service Tokens → Create `proyeksk-web`. Salin **Client ID** dan **Client Secret** (secret hanya tampil sekali).
2. Access → Applications → Add → Self-hosted → domain `face.tekkom2023.my.id`.
3. Policy: Action **Service Auth**, Include → Service Token → `proyeksk-web`. Dengan action Service Auth, request tanpa token valid dapat `403` (bukan redirect halaman login).

**Server Linux:** tidak perlu memasang apa pun. Container memanggil `https://face.tekkom2023.my.id` keluar lewat internet; `cloudflared` yang sudah ada di server hanya melayani dashboard masuk.

**Hasil:** di `/opt/proyeksk/.env`:
```env
FACE_SERVICE_URL=https://face.tekkom2023.my.id
FACE_SERVICE_KEY=<kunci>
CF_ACCESS_CLIENT_ID=<client id>.access
CF_ACCESS_CLIENT_SECRET=<client secret>
```
Helper `face-service.ts` mengirim header `CF-Access-Client-Id` dan `CF-Access-Client-Secret` hanya bila `CF_ACCESS_CLIENT_ID` terisi. `X-Face-Key` tetap wajib (lapis kedua bila policy Access salah konfigurasi). Uji §2.0 langkah 4 butuh tambahan `--header "CF-Access-Client-Id: ..." --header "CF-Access-Client-Secret: ..."`.

## 3. Perubahan Kode (semua opsi)

1. **Shared secret** — *aktif di `develop`, belum di-deploy.* `server.py`: middleware HTTP membandingkan header `X-Face-Key` dengan env `FACE_SERVICE_KEY` via `hmac.compare_digest`; salah/kosong → `401` di **semua** endpoint, termasuk `/health` (membocorkan daftar NIS) dan `/docs`. Tidak ada mode tanpa auth: env kosong → server menolak start. Dev lokal cukup `FACE_SERVICE_KEY=dev` di PC dan di `apps/web/.env.local`. Cek hidup tanpa kunci lewat `GET /api/face/health` di Next.js. Next.js: semua Route Handler memakai `faceFetch()` dari `src/lib/face-service.ts`, yang menambah `X-Face-Key` (dan header Cloudflare Access opsional).
2. **Bind FastAPI** — *aktif di `develop`, belum di-deploy.* Host/port lewat env bawaan uvicorn `UVICORN_HOST` (default `127.0.0.1`) dan `UVICORN_PORT` (default `8000`); jalankan tanpa `--host/--port` karena flag CLI menimpa env. Opsi A: `0.0.0.0` + firewall; opsi C: default. Service Windows: lihat §2.0.
3. **Timeout + pesan error** — *aktif di `develop`, belum di-deploy.* `faceFetch()` memasang `AbortSignal.timeout` (default 5 dtk; recognize 25, enroll 60, hapus embedding 15; angka per-route sama dengan sebelum helper). Ukuran lokal (Mac, frame JPEG 1280x720 ≈ 277 KB base64): `/recognize` decode+YuNet 9 ms, SFace 6 ms/wajah, `/enroll` 10 frame ≈ 150 ms; PC kelas 20x lebih lambat + upload ~2,8 MB lewat Tailscale/Cloudflare masih jauh di bawah 25/60 dtk. Jalur `/api/attendance` tetap 5 dtk: GET/DELETE sesi hanya baca memori, `/fingerprint/led` menunggu `LED_DONE` maks 2 dtk. Timeout / connection refused → `FaceOfflineError` → route membalas **503** `layanan wajah offline (ECONNREFUSED | timeout 5 dtk)`. FastAPI membalas 401 → route membalas 502 "face-service menolak X-Face-Key". UI sudah menampilkan `error` dari JSON / banner offline, tidak perlu diubah.
4. **Container ↔ Tailscale (opsi A).** Lihat §2.A.
5. **Env produksi baru:** server `FACE_SERVICE_URL`, `FACE_SERVICE_KEY`, opsional `CF_ACCESS_CLIENT_ID`/`CF_ACCESS_CLIENT_SECRET`; PC kelas `FACE_SERVICE_KEY`, `UVICORN_HOST`, `UVICORN_PORT`, `NEXT_API_URL`. Jangan ditulis ke vault.

## 4. Status

- Opsi jaringan: `TBD` (Tailscale atau Cloudflare Tunnel, keduanya tercatat di §2).
- Perubahan kode §3.1–3.3: **aktif di `develop`, belum di-deploy**, belum di-commit.
- Tindak lanjut: lindungi `/api/*` di Next.js (sesi login untuk route operator, kunci perangkat untuk `/api/fire/events`) sebelum face-service tersambung di produksi.
