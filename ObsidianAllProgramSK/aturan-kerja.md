# Aturan Kerja — WAJIB dibaca setiap sesi

## Git: JANGAN commit / push tanpa seizin user

- DILARANG `git commit`, `git push`, `git merge`, atau perintah tulis-riwayat lainnya **kecuali user memintanya eksplisit** di pesan yang sama.
- Pengecualian otomatis TIDAK ADA — termasuk "perubahan kecil", "cuma docs", atau "biar aman".
- Yang BOLEH tanpa izin: `git status`, `git diff`, `git log`, `git add` (staging saja, tanpa commit) — baca-saja, tidak mengubah riwayat.
- Alur baku: kerjakan perubahan → tunjukkan `git status`/`git diff` → **tanya user** → commit+push hanya setelah user setuju.
- Setelah `git commit`, **JANGAN langsung `git push`**. Biarkan commit tetap lokal; `push` HANYA bila user meminta eksplisit. Commit dan push adalah dua izin yang terpisah — izin commit BUKAN izin push.

## Git Branch: Ubah Kode Langsung di `develop` (Tanpa Buat Branch Baru)

- Perubahan kode dikerjakan **langsung di branch `develop`** tanpa membuat branch fitur baru (`feat/*`, `fix/*`, dll.).
- Pastikan repo aktif di branch `develop` sebelum mulai mengedit kode; **JANGAN** mengedit langsung di `main`.
- Tetap ikuti aturan izin eksplisit: **DILARANG** `git commit`, `git push`, atau `git merge` ke `main` tanpa perintah eksplisit user.

## Git Branch: JANGAN gabungkan branch tanpa izin

- DILARANG `git merge`, `git rebase` lintas branch, cherry-pick, atau memasukkan satu branch ke branch lain **kecuali user memintanya eksplisit**.
- **`feat/sensor-telemetry-display` (`fa617ab`) DILARANG digabung** ke branch mana pun dulu — user memutuskan branch ini tetap terpisah. Boleh di-push, tidak boleh di-merge/rebase ke branch lain.

## Alur Kerja Tetap: edit di `develop` → cek user → commit → push `develop` → merge `main`

- Branch kerja utama: **`develop`**. Perubahan masuk `main` hanya setelah user cek dan meminta merge eksplisit.
- Alur baku setiap pengerjaan, berurutan:
  1. Kerjakan perubahan langsung di branch **`develop`** (tanpa membuat branch baru).
  2. User cek hasil dulu.
  3. Commit dan push `develop` ke GitHub **SETELAH** user setuju.
  4. Merge `develop` ke `main` hanya bila user meminta eksplisit.
- Tetap berlaku: commit/push/merge masing-masing perlu perintah eksplisit user.

## Port & Proses Latar: JANGAN tinggalkan server menyala

- Program apa pun yang dijalankan untuk mengecek — **npm** (`next dev`, `next start`) dan **python** (`uvicorn`, skrip uji) — **WAJIB dimatikan** begitu pengecekan selesai. Jangan ditinggal hidup sampai turn berikutnya.
- Sebelum menjalankan server, cek dulu pemilik port: `netstat -ano | findstr :<port>`. DILARANG memakai port yang sedang dipegang proses lain — apalagi proses milik user.
- Port **8200 DILARANG** dipakai di mesin ini. Port itu masuk Windows dynamic port exclusion range (`netsh interface ipv4 show excludedportrange protocol=tcp` → `8135–8234`, dipesan Hyper-V/WinNAT), sehingga bind selalu gagal `[Errno 13] ... access permissions`. Face-service memakai **8000**.
- `[Errno 10048]` berarti port masih dipegang proses lain. Matikan pemiliknya dulu; jangan diam-diam pindah port tanpa memberi tahu user.
- Butuh server yang hidup lebih lama? Jalankan sebagai service bernama (`proc://<nama>`), lalu matikan eksplisit (`proc://<nama>/kill`) sebelum menutup sesi.
