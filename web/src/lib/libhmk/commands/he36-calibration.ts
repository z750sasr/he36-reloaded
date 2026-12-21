import type { Commander } from "$lib/keyboard/commander"
import { HMK_Command } from "./index"

const VERSION = 1
const KEY_COUNT = 36
let nextId = 0

enum Operation {
  Capabilities,
  Status,
  Key,
  Page,
  StartAll,
  StartKey,
  Cancel,
  Apply,
  Set,
  Lock,
  Reset,
  Automatic,
  Save,
  SaveStatus,
}

export const calibrationProgress = [
  "Idle",
  "Release key",
  "Press to bottom",
  "Repeat full press and release",
  "Complete",
  "Timed out",
  "Invalid reading",
] as const

export class HE36Calibration {
  constructor(private readonly commander: Commander) {}

  private async send(op: Operation, args: number[] = [], timeout?: number) {
    nextId = (nextId + 1) >>> 0 || 1
    const id = nextId
    const response = await this.commander.sendCommand({
      command: HMK_Command.HE36_ADAPTIVE_CALIBRATION,
      payload: [
        VERSION,
        op,
        id & 255,
        (id >>> 8) & 255,
        (id >>> 16) & 255,
        id >>> 24,
        ...args,
      ],
      timeout,
    })
    if (
      response.getUint8(0) !== VERSION ||
      response.getUint8(1) !== op ||
      response.getUint32(3, true) !== id
    )
      throw new Error("Invalid adaptive calibration response.")
    const code = response.getUint8(2)
    if (code === 2)
      throw new Error(
        "Release the keys and complete any guided calibration steps before trying again.",
      )
    if (code === 3) throw new Error("Calibration flash writes are unavailable.")
    if (code) throw new Error("The keyboard rejected the calibration request.")
    return response
  }

  private keyIndex(key: number) {
    if (!Number.isInteger(key) || key < 0 || key >= KEY_COUNT) {
      throw new RangeError("Invalid HE36 physical key index.")
    }
    return key
  }

  async capabilities() {
    const response = await this.send(Operation.Capabilities, [], 650)
    if (response.getUint8(11) !== KEY_COUNT) {
      throw new Error("Unexpected adaptive calibration layout.")
    }
    return {
      writable: !!response.getUint8(12),
      minimumSpan: response.getUint16(13, true),
      maximumSpan: response.getUint16(17, true),
    }
  }

  async status() {
    const r = await this.send(Operation.Status)
    return {
      guided: !!r.getUint8(11),
      timedOut: !!r.getUint8(12),
      automatic: !!r.getUint8(13),
      dirty: !!r.getUint8(14),
      revalidation: !!r.getUint8(15),
      gaps: r.getUint32(16, true),
      generation: r.getUint32(7, true),
    }
  }

  async key(key: number) {
    const r = await this.send(Operation.Key, [this.keyIndex(key)])
    if (r.getUint8(11) !== key)
      throw new Error("Calibration key response mismatch.")
    return {
      raw: r.getUint16(12, true),
      logical: r.getUint16(14, true),
      filtered: r.getUint16(16, true),
      rest: r.getUint16(18, true),
      bottom: r.getUint16(20, true),
      span: r.getUint16(22, true),
      noise: r.getUint16(24, true),
      travel: r.getUint16(26, true),
      flags: r.getUint16(28, true),
      distance: r.getUint8(30),
      progress: r.getUint8(31),
      dirty: !!r.getUint8(32),
      armed: !!r.getUint8(33),
      minimumTravel: r.getUint8(34),
      actuation: r.getUint8(35),
    }
  }

  async page(start: number) {
    const r = await this.send(Operation.Page, [this.keyIndex(start)])
    const count = r.getUint8(12)
    if (r.getUint8(11) !== start || count !== Math.min(6, KEY_COUNT - start)) {
      throw new Error("Calibration page response mismatch.")
    }
    return Array.from({ length: count }, (_, i) => {
      const offset = 13 + i * 8
      return {
        rest: r.getUint16(offset, true),
        bottom: r.getUint16(offset + 2, true),
        flags: r.getUint16(offset + 4, true),
        progress: r.getUint8(offset + 6),
        dirty: !!r.getUint8(offset + 7),
      }
    })
  }

  start(key?: number) {
    return key === undefined
      ? this.send(Operation.StartAll)
      : this.send(Operation.StartKey, [this.keyIndex(key)])
  }

  cancel() {
    return this.send(Operation.Cancel)
  }
  apply() {
    return this.send(Operation.Apply)
  }
  reset(key: number) {
    return this.send(Operation.Reset, [this.keyIndex(key)])
  }
  lock(key: number, locked: boolean) {
    return this.send(Operation.Lock, [this.keyIndex(key), Number(locked)])
  }
  automatic(enabled: boolean) {
    return this.send(Operation.Automatic, [0, Number(enabled)])
  }

  set(key: number, rest: number, bottom: number) {
    if (
      ![rest, bottom].every((v) => Number.isInteger(v) && v >= 0 && v <= 4095)
    ) {
      throw new RangeError(
        "Calibration endpoints must be within the 12-bit ADC range.",
      )
    }
    return this.send(Operation.Set, [
      this.keyIndex(key),
      rest & 255,
      rest >> 8,
      bottom & 255,
      bottom >> 8,
    ])
  }

  save() {
    return this.send(Operation.Save)
  }
  async saveStatus() {
    const r = await this.send(Operation.SaveStatus)
    return { state: r.getUint8(11), id: r.getUint32(12, true) }
  }
}
