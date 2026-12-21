import type { Commander } from "$lib/keyboard/commander"
import { HMK_Command } from "."

type Reading = [label: string, value: number, unit?: string]
export type HE36DiagnosticGroup = { title: string; readings: Reading[] }

const usbNames = [
  "Queue depth",
  "Queue capacity",
  "Queue high-water mark",
  "Queue overflows",
  "Expired reports",
  "Discarded reports",
  "Commits during resynchronization",
  "Failed transfers",
  "Unexpected completions",
  "Invalid completion lengths",
  "Endpoint ready without completion",
]
const rgbNames = [
  "Scheduled frames",
  "Rendered frames",
  "Changed frames",
  "Unchanged frames skipped",
  "DMA transmissions started",
  "DMA transmissions completed",
  "DMA errors",
  "Missed deadlines",
  "Obsolete frames discarded",
  "Encoding restarts",
]
const adcNames = [
  "Valid banks",
  "Acquired matrices",
  "Published banks",
  "Processed banks",
  "Processed matrices",
  "DMA errors",
  "Synchronization errors",
  "Unexpected triggers",
  "Timeouts",
  "DMA IRQ entries",
  "Queue overflows",
  "Dropped banks",
  "Queue high-water mark",
  "Acquisition restarts",
]

const elapsed = (first: number, last: number) => (last - first) >>> 0

async function page(commander: Commander, command: HMK_Command, index: number) {
  const response = await commander.sendCommand({
    command,
    payload: command === HMK_Command.HE36_SCAN_TELEMETRY ? [index] : [1, index],
  })
  if (
    response.byteLength !== 63 ||
    response.getUint8(0) !== 1 ||
    response.getUint8(1) !== index ||
    response.getUint8(2) !== 0
  )
    throw new Error("The keyboard returned an invalid diagnostic page.")
  return Array.from({ length: 15 }, (_, i) =>
    response.getUint32(3 + i * 4, true),
  )
}

export async function he36Diagnostics(
  commander: Commander,
): Promise<HE36DiagnosticGroup[]> {
  const scan = (index: number) =>
    page(commander, HMK_Command.HE36_SCAN_TELEMETRY, index)
  const transport = (index: number) =>
    page(commander, HMK_Command.HE36_TRANSPORT_DIAGNOSTICS, index)
  const configuration = await scan(0)
  const usb = await transport(0)
  const sampleRgb = async (index: number) => {
    const started = performance.now()
    const values = await transport(index)
    const time = (started + performance.now()) / 2
    return { values, time }
  }
  const firstKeys = await sampleRgb(1)
  const firstBar = await sampleRgb(2)
  const time1 = await scan(2)
  const time2 = await scan(3)
  const timing = await scan(4)
  const first = await scan(1)
  await new Promise<void>((resolve) => setTimeout(resolve, 350))
  const last = await scan(1)
  const lastKeys = await sampleRgb(1)
  const lastBar = await sampleRgb(2)
  const tickHz = configuration[13]
  const ticks = elapsed(first[0], last[0])
  if (!tickHz || !ticks)
    throw new Error("The ADC telemetry clock did not advance.")
  const rate = (i: number) => (elapsed(first[i], last[i]) * tickHz) / ticks
  const us = (ticks: number) => (ticks * 1_000_000) / tickHz

  function rgbGroup(
    title: string,
    first: Awaited<ReturnType<typeof sampleRgb>>,
    last: Awaited<ReturnType<typeof sampleRgb>>,
  ): HE36DiagnosticGroup {
    const { values } = last
    const fps = (index: number) =>
      (elapsed(first.values[index], values[index]) * 1000) /
      (last.time - first.time)
    return {
      title,
      readings: [
        ["Scheduled rate (sampled)", fps(0), "FPS"],
        ["Rendered rate (sampled)", fps(1), "FPS"],
        ["Completed DMA rate (sampled)", fps(5), "FPS"],
        ...rgbNames.map((label, i): Reading => [label, values[i]]),
        ["Maximum render time", us(values[10]), "µs"],
        ["Maximum encoding time", values[11], "µs"],
        ["Last completed-frame interval", values[12], "µs"],
        ["Maximum completed-frame interval", values[13], "µs"],
      ],
    }
  }

  return [
    {
      title: "ADC acquisition",
      readings: [
        ["Acquired scan rate", rate(2), "Hz"],
        ["Processed scan rate", rate(5), "Hz"],
        ...adcNames.map((label, i): Reading => [label, last[i + 1]]),
        ["Bank target overruns", configuration[14]],
        ["Maximum bank interval", us(time1[2]), "µs"],
        ["Maximum scanner service interval", us(time1[5]), "µs"],
        ["Maximum foreground processing time", us(time2[11]), "µs"],
        ["Maximum DMA ISR time", us(time2[14]), "µs"],
        ["Settings pauses", timing[3]],
        ["Maximum settings pause", us(timing[2]), "µs"],
      ],
    },
    {
      title: "USB keyboard transport",
      readings: [
        ...usbNames.map((label, i): Reading => [label, usb[i]]),
        ["Maximum retired transfer age", usb[11], "ms"],
        ["Queue age limit", usb[12], "ms"],
      ],
    },
    rgbGroup("Keyboard RGB", firstKeys, lastKeys),
    rgbGroup("Lightbar RGB", firstBar, lastBar),
  ]
}

export async function he36UsbStatus(commander: Commander) {
  const read = async (index: number) => {
    const r = await commander.sendCommand({
      command: HMK_Command.HE36_USB_STATUS_PAGES,
      payload: [0, index, 1],
    })
    if (
      r.byteLength !== 63 ||
      r.getUint8(0) ||
      r.getUint8(1) !== 1 ||
      r.getUint8(2) !== index ||
      r.getUint8(3) !== 3
    )
      throw new Error("Invalid USB diagnostics response.")
    return Array.from({ length: 14 }, (_, i) => r.getUint32(7 + i * 4, true))
  }
  const cfg = await read(0)
  const io = await read(1)
  const queue = await read(2)
  const supportedRates = [0, 8000, 4000, 2000, 1000, 500, 250, 125]
  const interval =
    cfg[0] === 2 ? 125 * 2 ** Math.max(0, cfg[3] - 1) : cfg[3] * 1000
  return {
    completed: io[3],
    readings: [
      [
        "USB speed",
        ["Unconfigured", "Full speed", "High speed"][cfg[0]] ?? "Unknown",
      ],
      ["Requested polling", String(supportedRates[cfg[1]]) + " Hz"],
      ["Active boot configuration", String(supportedRates[cfg[2]]) + " Hz"],
      ["Descriptor interval", cfg[3] + " (" + interval + " us)"],
      ["Mounted", cfg[4] ? "Yes" : "No"],
      ["Suspended", cfg[5] ? "Yes" : "No"],
      ["Host keyboard protocol", cfg[6] === 0 ? "Boot" : "Report"],
      ["Active keyboard report size", cfg[7] + " bytes"],
      ["Idle interval", cfg[8] ? cfg[8] + " ms" : "On change"],
      ...[
        "Submission attempts",
        "Accepted submissions",
        "Rejected submissions",
        "Successful reports",
        "Failed reports",
        "Unexpected completions",
        "Invalid completion lengths",
        "Endpoint ready without completion",
      ].map((label, i) => [label, io[i]]),
      ["Transfer in flight", io[8] ? "Yes" : "No"],
      ["Maximum pending time", io[9] + " ms"],
      ["Queue depth / capacity", queue[0] + " / " + queue[2]],
      ["Queue high-water mark", queue[1]],
      ["Queue overflows", queue[3]],
      ["Expired queue records", queue[4]],
      ["Discarded queue records", queue[5]],
      ["Commits during resynchronization", queue[6]],
      ["Neutral resynchronizations", queue[7]],
      ["Maximum queue wait", queue[8] + " ms"],
      ["Queue age limit", queue[9] + " ms"],
    ] as [string, number | string][],
  }
}
export type HE36UsbStatus = Awaited<ReturnType<typeof he36UsbStatus>>
