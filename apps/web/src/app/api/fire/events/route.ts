import { NextResponse } from "next/server";
import { supabaseServer } from "@/lib/supabase-server";

export const dynamic = "force-dynamic";

type FireEventRow = {
  event_id: string;
  device_id: string;
  class_id: string | null;
  is_flame: boolean;
  adc_value: number | null;
  created_at: string;
};

type DeviceRow = {
  device_id: string;
  name: string;
  type: string;
  class_id: string | null;
  is_active: boolean;
};

function isMissingTable(err: { code?: string } | null): boolean {
  return err?.code === "PGRST205";
}

// GET /api/fire/events?class_id=...&limit=20 — riwayat deteksi api KY-026.
export async function GET(request: Request) {
  try {
    const { searchParams } = new URL(request.url);
    const classId = searchParams.get("class_id");
    const limitNum = Number(searchParams.get("limit") ?? 20);
    const limit = Math.min(
      Math.max(Number.isFinite(limitNum) ? Math.trunc(limitNum) : 20, 1),
      100
    );

    const eventsQuery = supabaseServer
      .from("fire_events")
      .select("event_id, device_id, class_id, is_flame, adc_value, created_at")
      .order("created_at", { ascending: false })
      .limit(limit);
    const devicesQuery = supabaseServer
      .from("devices")
      .select("device_id, name, class_id, last_seen_at")
      .eq("type", "fingerprint_esp32")
      .eq("is_active", true);

    const [eventsRes, devicesRes, cfgRes] = await Promise.all([
      classId ? eventsQuery.eq("class_id", classId) : eventsQuery,
      classId ? devicesQuery.eq("class_id", classId) : devicesQuery,
      supabaseServer
        .from("app_config")
        .select("value")
        .eq("key", "device_offline_seconds")
        .maybeSingle(),
    ]);

    // Tabel belum dibuat (supabase/2026-11-29_fire_events.sql).
    if (isMissingTable(eventsRes.error))
      return NextResponse.json({ table_ready: false, latest: null, events: [] });
    if (eventsRes.error) throw eventsRes.error;
    if (devicesRes.error) throw devicesRes.error;

    const offlineSec =
      typeof cfgRes.data?.value === "number" ? cfgRes.data.value : 60;
    const devices = (devicesRes.data ?? []) as unknown as Array<{
      device_id: string;
      name: string;
      class_id: string | null;
      last_seen_at: string | null;
    }>;
    const events = (eventsRes.data ?? []) as unknown as FireEventRow[];
    const latest = events[0] ?? null;
    const latestDevice = latest
      ? devices.find((d) => d.device_id === latest.device_id)
      : undefined;
    const latestRef = latestDevice?.last_seen_at ?? latest?.created_at ?? null;
    const latestRefMs = latestRef ? new Date(latestRef).getTime() : NaN;

    return NextResponse.json({
      table_ready: true,
      latest: latest
        ? {
            ...latest,
            device_name: latestDevice?.name ?? null,
            stale:
              !Number.isFinite(latestRefMs) ||
              (Date.now() - latestRefMs) / 1000 > offlineSec,
          }
        : null,
      events,
      devices,
      device_offline_seconds: offlineSec,
    });
  } catch (err: unknown) {
    return NextResponse.json(
      { error: err instanceof Error ? err.message : String(err) },
      { status: 500 }
    );
  }
}

// POST /api/fire/events — dipanggil face-service tiap transisi + heartbeat.
export async function POST(request: Request) {
  try {
    const body = (await request.json().catch(() => null)) as Record<
      string,
      unknown
    > | null;
    if (!body || typeof body.is_flame !== "boolean")
      return NextResponse.json(
        { error: "is_flame wajib boolean" },
        { status: 400 }
      );
    const isFlame = body.is_flame;

    if (body.device_id !== undefined && typeof body.device_id !== "string")
      return NextResponse.json(
        { error: "device_id harus string" },
        { status: 400 }
      );
    const deviceId =
      (typeof body.device_id === "string" ? body.device_id.trim() : "") || null;

    let adc: number | null = null;
    if (body.adc_value !== undefined && body.adc_value !== null) {
      const n = body.adc_value;
      if (typeof n !== "number" || !Number.isInteger(n) || n < 0 || n > 4095)
        return NextResponse.json(
          { error: "adc_value harus integer 0..4095" },
          { status: 400 }
        );
      adc = n;
    }

    // 1. Resolve perangkat pelapor.
    let dev: DeviceRow;
    if (deviceId) {
      const res = await supabaseServer
        .from("devices")
        .select("device_id, name, type, class_id, is_active")
        .eq("device_id", deviceId)
        .maybeSingle();
      if (res.error) throw res.error;
      if (!res.data)
        return NextResponse.json(
          { error: `perangkat tidak terdaftar: ${deviceId}` },
          { status: 404 }
        );
      dev = res.data as unknown as DeviceRow;
      if (!dev.is_active)
        return NextResponse.json(
          { error: `perangkat dinonaktifkan: ${deviceId}` },
          { status: 403 }
        );
      if (dev.type !== "fingerprint_esp32")
        return NextResponse.json(
          { error: `perangkat ${deviceId} bukan sensor api fingerprint` },
          { status: 403 }
        );
    } else {
      const res = await supabaseServer
        .from("devices")
        .select("device_id, name, type, class_id, is_active")
        .eq("type", "fingerprint_esp32")
        .eq("is_active", true);
      if (res.error) throw res.error;
      const candidates = (res.data ?? []) as unknown as DeviceRow[];
      if (candidates.length === 0)
        return NextResponse.json(
          { error: "tidak ada perangkat fingerprint_esp32 aktif" },
          { status: 404 }
        );
      if (candidates.length > 1)
        return NextResponse.json(
          { error: "lebih dari satu perangkat aktif; kirim device_id eksplisit" },
          { status: 400 }
        );
      dev = candidates[0];
    }

    // 2. Heartbeat perangkat (tetap tersimpan walau riwayat belum bisa ditulis).
    const nowIso = new Date().toISOString();
    const hb: Record<string, unknown> = {
      status: "online",
      last_seen_at: nowIso,
      last_data_at: nowIso,
    };
    if (typeof body.firmware_version === "string" && body.firmware_version)
      hb.firmware_version = body.firmware_version;
    const hbRes = await supabaseServer
      .from("devices")
      .update(hb)
      .eq("device_id", dev.device_id);
    if (hbRes.error) throw hbRes.error;

    // 3. Tulis riwayat hanya saat status berubah (anti-banjir heartbeat).
    const prev = await supabaseServer
      .from("fire_events")
      .select("event_id, is_flame")
      .eq("device_id", dev.device_id)
      .order("created_at", { ascending: false })
      .limit(1)
      .maybeSingle();
    if (isMissingTable(prev.error))
      return NextResponse.json(
        {
          error:
            "tabel fire_events belum dibuat; jalankan supabase/2026-11-29_fire_events.sql",
        },
        { status: 503 }
      );
    if (prev.error) throw prev.error;

    const prevRow = prev.data as { event_id: string; is_flame: boolean } | null;
    const inserted = !prevRow || prevRow.is_flame !== isFlame;
    let eventId: string | null = null;
    if (inserted) {
      const ins = await supabaseServer
        .from("fire_events")
        .insert({
          device_id: dev.device_id,
          class_id: dev.class_id,
          is_flame: isFlame,
          adc_value: adc,
        })
        .select("event_id")
        .single();
      if (isMissingTable(ins.error))
        return NextResponse.json(
          {
            error:
              "tabel fire_events belum dibuat; jalankan supabase/2026-11-29_fire_events.sql",
          },
          { status: 503 }
        );
      if (ins.error) throw ins.error;
      const insRow = ins.data as unknown as { event_id: string };
      eventId = insRow.event_id;
    }

    return NextResponse.json({
      ok: true,
      device_id: dev.device_id,
      class_id: dev.class_id,
      is_flame: isFlame,
      adc_value: adc,
      inserted,
      event_id: eventId,
    });
  } catch (err: unknown) {
    return NextResponse.json(
      { error: err instanceof Error ? err.message : JSON.stringify(err) },
      { status: 500 }
    );
  }
}
