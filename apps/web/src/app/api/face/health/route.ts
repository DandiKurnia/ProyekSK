import { NextResponse } from "next/server";
import { faceErrorStatus, faceFetch } from "@/lib/face-service";

// Proxy server-to-server ke face-service lokal (YuNet + SFace).
// Browser tidak langsung hit face-service agar bebas masalah CORS/origin.
export async function GET() {
  try {
    const res = await faceFetch("/health");
    const data = await res.json();
    return NextResponse.json(data, { status: res.status });
  } catch (err: unknown) {
    return NextResponse.json(
      {
        status: "offline",
        error: err instanceof Error ? err.message : String(err),
      },
      { status: faceErrorStatus(err) }
    );
  }
}
