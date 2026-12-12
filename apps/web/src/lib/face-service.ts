// Satu pintu panggilan server-to-server ke FastAPI face-service di PC kelas.
// Browser tidak pernah memanggil FastAPI langsung; semua lewat Route Handler.
const FACE_URL = process.env.FACE_SERVICE_URL ?? "http://127.0.0.1:8000";

/** PC kelas mati / tidak terjangkau / timeout. Route membalas 503, bukan 500. */
export class FaceOfflineError extends Error {}

export async function faceFetch(
  path: string,
  { timeoutMs = 5000, ...init }: RequestInit & { timeoutMs?: number } = {}
): Promise<Response> {
  const headers = new Headers(init.headers);
  headers.set("X-Face-Key", process.env.FACE_SERVICE_KEY ?? "");
  // Hanya jalur Cloudflare Tunnel: service token Cloudflare Access (kosong = tidak dikirim).
  if (process.env.CF_ACCESS_CLIENT_ID) {
    headers.set("CF-Access-Client-Id", process.env.CF_ACCESS_CLIENT_ID);
    headers.set("CF-Access-Client-Secret", process.env.CF_ACCESS_CLIENT_SECRET ?? "");
  }
  let res: Response;
  try {
    res = await fetch(`${FACE_URL}${path}`, {
      ...init,
      headers,
      signal: AbortSignal.timeout(timeoutMs),
    });
  } catch (err: unknown) {
    // "fetch failed" tidak informatif; kode aslinya (ECONNREFUSED, ENOTFOUND, ...) ada di `cause`.
    const e = err as { name?: string; message?: string; cause?: { code?: string } };
    const why = e.name === "TimeoutError" ? `timeout ${timeoutMs / 1000} dtk` : e.cause?.code ?? e.message;
    throw new FaceOfflineError(`layanan wajah offline (${why})`);
  }
  if (res.status === 401) {
    throw new Error("face-service menolak X-Face-Key (401): samakan FACE_SERVICE_KEY di server dan PC kelas");
  }
  return res;
}

/** Status untuk blok catch: 503 bila face-service offline, selain itu `fallback`. */
export function faceErrorStatus(err: unknown, fallback = 502): number {
  return err instanceof FaceOfflineError ? 503 : fallback;
}
