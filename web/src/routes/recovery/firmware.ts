import { z } from "zod"

const appStart = 0x08000100
export const capacity = 0x1de00
const manifest = z.object({
  version: z.string().regex(/^\d+\.\d+\.\d+$/),
  filename: z.string(),
  size: z.number().int(),
  sha256: z.string().regex(/^[a-f0-9]{64}$/),
  experimental: z.literal("early-bank-8us").optional(),
})

export type BundledFirmware = z.infer<typeof manifest>

export function firmwareLabel(release: BundledFirmware) {
  return release.experimental === "early-bank-8us"
    ? "Experimental · early bank · 8 µs minimum"
    : "Latest build"
}

export async function latestFirmware(base: string, request = fetch) {
  const response = await request(base + "/firmware/latest.json", {
    cache: "no-store",
  })
  if (!response.ok) throw new Error("Could not load the firmware manifest.")
  const release = manifest.parse(await response.json())
  if (release.filename !== "he36-" + release.version + ".bin")
    throw new Error("Invalid HE36 firmware filename.")
  validateImageSize(release.size)
  return release
}

export async function downloadFirmware(
  base: string,
  release: BundledFirmware,
  request = fetch,
) {
  const response = await request(base + "/firmware/" + release.filename, {
    cache: "no-store",
  })
  if (!response.ok) throw new Error("Could not download the latest firmware.")
  const bytes = await response.arrayBuffer()
  if (bytes.byteLength !== release.size)
    throw new Error("The firmware size does not match its manifest.")
  const digest = Array.from(
    new Uint8Array(await crypto.subtle.digest("SHA-256", bytes)),
    (byte) => byte.toString(16).padStart(2, "0"),
  ).join("")
  if (digest !== release.sha256)
    throw new Error("The downloaded firmware failed its integrity check.")
  return bytes
}

export function validateImageSize(size: number) {
  if (size < 512 || size > capacity || size % 4)
    throw new Error("Invalid HE36 application size.")
}

export function validateImage(bytes: Uint8Array) {
  validateImageSize(bytes.length)
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength)
  const upper = view.getUint32(0, true)
  const lower = view.getInt32(4, true)
  const handler = (upper & ~0xfff) + (lower >> 20)
  if (
    (upper & 0xfff) !== 0x2b7 ||
    (lower & 0xfffff) !== 0x28293 ||
    view.getUint32(8, true) !== 0x28067 ||
    view.getUint32(12, true) !== 0x46363348 ||
    view.getUint32(16, true) !== appStart ||
    view.getUint32(64, true) !== 0x20007e00 ||
    handler & 1 ||
    handler < appStart + 0x1e0 ||
    handler >= appStart + bytes.length
  )
    throw new Error(
      "Use an HE36 Foundation application BIN linked at 0x08000100.",
    )
}
