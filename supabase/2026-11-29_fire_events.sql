-- Riwayat deteksi api KY-026 (docs/database.md §15).
-- Firmware ESP32 mengirim event serial `FLAME <0|1> <adc>` tiap status berubah
-- + heartbeat 10 dtk; face-service meneruskan ke POST /api/fire/events.
-- Jalankan sekali di Supabase → SQL Editor.

create table if not exists public.fire_events (
  event_id   uuid primary key default gen_random_uuid(),
  device_id  text not null references public.devices (device_id) on delete cascade,
  class_id   text references public.classes (class_id),
  is_flame   boolean not null,
  adc_value  smallint check (adc_value is null or (adc_value >= 0 and adc_value <= 4095)),
  created_at timestamptz not null default now()
);

create index if not exists fire_events_device_created_idx
  on public.fire_events (device_id, created_at desc);
create index if not exists fire_events_class_created_idx
  on public.fire_events (class_id, created_at desc);

-- RLS aktif + policy baca untuk klien browser yang sudah login agar channel
-- Realtime `postgres_changes` menerima INSERT fire_events. Route Handler
-- memakai service-role (bypass RLS) untuk INSERT/SELECT.
alter table public.fire_events enable row level security;
drop policy if exists fire_events_select_authenticated on public.fire_events;
create policy fire_events_select_authenticated
  on public.fire_events for select to authenticated using (true);

do $$
begin
  alter publication supabase_realtime add table public.fire_events;
exception when duplicate_object then null;
end $$;

notify pgrst, 'reload schema';
