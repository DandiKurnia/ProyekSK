-- Hapus sisa tabel & perangkat DHT11 (diganti sensor api KY-026 / fire_events).
-- Jalankan sekali di Supabase -> SQL Editor.

drop table if exists public.classroom_env cascade;

delete from public.devices
where device_id = 'ENV-XII-RPL-1' or type = 'env_esp32';

notify pgrst, 'reload schema';
