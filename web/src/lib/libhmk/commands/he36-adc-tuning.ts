/* Experimental ADC timing overrides for the HE36 settings journal. */
import type { Commander } from "$lib/keyboard/commander"
import { HMK_Command, HMK_RAW_HID_EP_SIZE } from "."

export type HE36AdcTuning = {
  sampleCode: number
  settleUs: number
}

export const HE36_ADC_SAMPLE_CYCLES = [
  1.5, 7.5, 13.5, 28.5, 41.5, 55.5, 71.5, 239.5,
] as const
export const HE36_ADC_SETTLE_MIN_US = 1
export const HE36_ADC_SETTLE_MAX_US = 500

export async function he36AdcTuning(
  commander: Commander,
  tuning?: HE36AdcTuning,
): Promise<HE36AdcTuning> {
  if (
    tuning &&
    (!Number.isInteger(tuning.sampleCode) ||
      tuning.sampleCode < 0 ||
      tuning.sampleCode >= HE36_ADC_SAMPLE_CYCLES.length ||
      !Number.isInteger(tuning.settleUs) ||
      tuning.settleUs < HE36_ADC_SETTLE_MIN_US ||
      tuning.settleUs > HE36_ADC_SETTLE_MAX_US)
  ) {
    throw new RangeError("Invalid HE36 ADC timing values.")
  }
  const response = await commander.sendCommand({
    command: HMK_Command.HE36_ADC_TUNING,
    payload: tuning
      ? [1, tuning.sampleCode, tuning.settleUs & 0xff, tuning.settleUs >>> 8]
      : [0, 0, 0, 0],
  })
  if (response.byteLength !== HMK_RAW_HID_EP_SIZE - 1) {
    throw new Error("Invalid HE36 ADC tuning response.")
  }
  const status = response.getUint8(0)
  const operation = response.getUint8(1)
  const actual = {
    sampleCode: response.getUint8(2),
    settleUs: response.getUint16(3, true),
  }
  if (
    status !== 0 ||
    operation !== Number(tuning !== undefined) ||
    actual.sampleCode >= HE36_ADC_SAMPLE_CYCLES.length ||
    actual.settleUs < HE36_ADC_SETTLE_MIN_US ||
    actual.settleUs > HE36_ADC_SETTLE_MAX_US ||
    (tuning &&
      (actual.sampleCode !== tuning.sampleCode ||
        actual.settleUs !== tuning.settleUs))
  ) {
    throw new Error("The keyboard did not confirm the ADC timing settings.")
  }
  return actual
}
