import type { Commander } from "$lib/keyboard/commander"
import { HMK_Command } from "."

export const he36PollingRates = [8000, 4000, 2000, 1000, 500, 250, 125] as const

export type HE36PollingRate = (typeof he36PollingRates)[number]

export type HE36Polling = {
  requested: HE36PollingRate
  active: HE36PollingRate
  highSpeed: boolean
}

export async function he36Polling(
  commander: Commander,
  rate?: HE36PollingRate,
): Promise<HE36Polling> {
  const interval = rate === undefined ? 0 : he36PollingRates.indexOf(rate) + 1
  if (rate !== undefined && !interval)
    throw new RangeError("Invalid HE36 polling rate.")

  const response = await commander.sendCommand({
    command: HMK_Command.HE36_USB_POLLING,
    payload: rate === undefined ? [0] : [1, interval],
  })
  const requested = he36PollingRates[response.getUint8(1) - 1]
  const active = he36PollingRates[response.getUint8(2) - 1]
  const speed = response.getUint8(3)
  if (
    response.getUint8(0) ||
    !requested ||
    !active ||
    speed > 1 ||
    (rate !== undefined && requested !== rate)
  ) {
    throw new Error("Keyboard did not confirm the USB polling rate.")
  }
  return { requested, active, highSpeed: speed === 1 }
}
