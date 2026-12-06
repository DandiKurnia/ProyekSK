// Akumulasi durasi duduk vs kosong/izin per kursi per hari (WIB).
// Pure (tanpa DB) agar mudah diuji; skema Supabase tidak berubah.
// "Kosong" = izin sementara / bangun, bukan absen permanen.

export const DEFAULT_MAX_AWAY_SECONDS = 600; // 10 menit total toleransi izin
export const DEFAULT_MIN_OCCUPANCY_PCT = 75; // minimal 75% waktu duduk

const DAY_MS = 86_400_000;
const WIB_OFFSET_MS = 7 * 3_600_000;

export type SeatComplianceStatus =
  | "not_seated"
  | "present"
  | "away_ok"
  | "away_exceeded";

export interface SeatDailySummary {
  occupied_seconds: number;
  away_seconds: number;
  current_away_seconds: number;
  leave_count: number;
  occupancy_pct: number | null;
  compliance: SeatComplianceStatus;
  first_occupied_at: string | null;
  max_away_seconds: number;
  min_occupancy_pct: number;
}

export interface SeatEventLite {
  old_status: string | null;
  new_status: string;
  created_at: string;
}

/** Awal hari WIB (UTC+7) dalam epoch ms untuk `nowMs`. */
export function startOfDayJakartaMs(nowMs: number): number {
  return Math.floor((nowMs + WIB_OFFSET_MS) / DAY_MS) * DAY_MS - WIB_OFFSET_MS;
}

/** Awal hari WIB sebagai ISO literal, mis. `2026-12-06T00:00:00+07:00`. */
export function startOfDayJakartaIso(nowMs: number): string {
  const d = new Date(startOfDayJakartaMs(nowMs) + WIB_OFFSET_MS);
  const p = (n: number) => String(n).padStart(2, "0");
  return `${d.getUTCFullYear()}-${p(d.getUTCMonth() + 1)}-${p(
    d.getUTCDate()
  )}T00:00:00+07:00`;
}

export function computeSeatDailySummary(params: {
  events: SeatEventLite[];
  currentStatus: string;
  updatedAt: string | null;
  stale: boolean;
  nowMs: number;
  windowStartMs?: number;
  maxAwaySeconds?: number;
  minOccupancyPct?: number;
}): SeatDailySummary {
  const {
    events,
    currentStatus,
    updatedAt,
    stale,
    nowMs,
    windowStartMs,
    maxAwaySeconds = DEFAULT_MAX_AWAY_SECONDS,
    minOccupancyPct = DEFAULT_MIN_OCCUPANCY_PCT,
  } = params;

  const dayStartMs = startOfDayJakartaMs(nowMs);
  const effectiveStartMs =
    windowStartMs !== undefined && Number.isFinite(windowStartMs)
      ? Math.min(nowMs, Math.max(dayStartMs, windowStartMs))
      : dayStartMs;

  // Timestamp di luar [effectiveStartMs, nowMs] dibuang agar reset ringkasan
  // (dan masa depan) tidak memengaruhi durasi.
  const timeline = events
    .map((e) => ({
      status: e.new_status,
      old: e.old_status,
      t: Date.parse(e.created_at),
    }))
    .filter(
      (e) =>
        Number.isFinite(e.t) && e.t >= effectiveStartMs && e.t <= nowMs
    )
    .sort((a, b) => a.t - b.t);

  const first = timeline[0];
  const firstOccupiedIdx = timeline.findIndex((e) => e.status === "occupied");

  // Titik mulai segmen:
  // - event pertama ber-old_status "occupied": kursi sudah terisi sebelum
  //   effectiveStartMs (awal hari / waktu reset) -> hitung dari titik itu;
  // - ada event occupied: mulai dari event itu;
  // - hanya heartbeat (tanpa event) tapi status sekarang occupied: jika reset
  //   aktif, mulai bersih dari waktu reset; selain itu updatedAt di-clamp ke
  //   [awal hari, nowMs] (updatedAt bisa heartbeat 20 dtk, jadi hitungan ini
  //   batas bawah aman, bukan waktu duduk sebenarnya).
  let startMs: number;
  let firstOccupiedAt: string;
  if (first?.old === "occupied") {
    startMs = effectiveStartMs;
    firstOccupiedAt = new Date(effectiveStartMs).toISOString();
  } else if (firstOccupiedIdx >= 0) {
    startMs = timeline[firstOccupiedIdx].t;
    firstOccupiedAt = new Date(startMs).toISOString();
  } else if (currentStatus === "occupied") {
    if (effectiveStartMs > dayStartMs) {
      startMs = effectiveStartMs;
    } else {
      const upd = updatedAt ? Date.parse(updatedAt) : NaN;
      startMs = Number.isFinite(upd)
        ? Math.min(nowMs, Math.max(dayStartMs, upd))
        : dayStartMs;
    }
    firstOccupiedAt = new Date(startMs).toISOString();
  } else {
    return {
      occupied_seconds: 0,
      away_seconds: 0,
      current_away_seconds: 0,
      leave_count: 0,
      occupancy_pct: null,
      compliance: "not_seated",
      first_occupied_at: null,
      max_away_seconds: maxAwaySeconds,
      min_occupancy_pct: minOccupancyPct,
    };
  }

  let status = "occupied";
  let cursor = startMs;
  let occupiedSeconds = 0;
  let awaySeconds = 0;
  let leaveCount = 0;
  let awaySegmentStartMs: number | null = null;

  for (const e of timeline) {
    if (e.t < cursor) continue; // sebelum titik mulai; timestamp identik tetap diproses
    const delta = Math.max(0, (e.t - cursor) / 1000);
    if (status === "occupied") occupiedSeconds += delta;
    else if (status === "empty") awaySeconds += delta;
    if (e.status !== status) {
      if (status === "occupied" && e.status === "empty") leaveCount++;
      // Hanya transisi masuk "empty" yang menandai awal segmen; event "empty"
      // berurutan tidak boleh mereset awal bangun.
      if (e.status === "empty") awaySegmentStartMs = e.t;
      status = e.status;
    }
    cursor = e.t;
  }

  // Sensor stale: durasi berhenti di updatedAt / event terakhir agar offline
  // tidak menambah durasi palsu. endMs tidak pernah melewati nowMs.
  let endMs = nowMs;
  if (stale) {
    const tailMs = timeline.length ? timeline[timeline.length - 1].t : startMs;
    const updMs = updatedAt ? Date.parse(updatedAt) : NaN;
    endMs = Math.min(
      nowMs,
      Math.max(Number.isFinite(updMs) ? updMs : startMs, tailMs)
    );
  }
  const tailSeconds = Math.max(0, (endMs - cursor) / 1000);
  if (status === "occupied") occupiedSeconds += tailSeconds;
  else if (status === "empty") awaySeconds += tailSeconds;

  const occupied = Math.round(occupiedSeconds);
  const away = Math.round(awaySeconds);
  const total = occupied + away;
  const occupancyPct =
    total > 0 ? Math.round((occupied / total) * 1000) / 10 : null;

  const compliance: SeatComplianceStatus =
    away > maxAwaySeconds ||
    (occupancyPct !== null && occupancyPct < minOccupancyPct)
      ? "away_exceeded"
      : status === "empty"
        ? "away_ok"
        : "present";

  return {
    occupied_seconds: occupied,
    away_seconds: away,
    current_away_seconds:
      status === "empty"
        ? Math.max(
            0,
            Math.round((endMs - (awaySegmentStartMs ?? cursor)) / 1000)
          )
        : 0,
    leave_count: leaveCount,
    occupancy_pct: occupancyPct,
    compliance,
    first_occupied_at: firstOccupiedAt,
    max_away_seconds: maxAwaySeconds,
    min_occupancy_pct: minOccupancyPct,
  };
}
