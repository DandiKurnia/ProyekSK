import { NextResponse } from "next/server";
import { faceErrorStatus, faceFetch } from "@/lib/face-service";
// GET /api/fingerprint/status — pantau kesehatan ESP32 + R503 via jembatan USB Serial.
// 503 bila kabel/port belum terhubung agar UI menampilkan banner masalah hardware, bukan nilai nol.
export const dynamic = "force-dynamic";

export async function GET() {
  try {
    const res = await faceFetch("/fingerprint/status");
    if (!res.ok) throw new Error(`face-service HTTP ${res.status}`);
    const data = await res.json();
    if (!data.connected) {
      return NextResponse.json({ ...data, error: "fingerprint tidak terhubung" }, { status: 503 });
    }
    return NextResponse.json(data);
  } catch (err: unknown) {
    return NextResponse.json(
      { connected: false, error: err instanceof Error ? err.message : String(err) },
      { status: faceErrorStatus(err) }
    );
  }
}
