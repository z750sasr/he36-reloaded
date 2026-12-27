/* HE36 per-profile RGB commands and explicit onboard settings save. */
import type { Commander } from "$lib/keyboard/commander"
import type { KeyboardMetadata } from "$lib/keyboard/metadata"
import { HMK_Command } from "."

export async function saveHE36Settings(commander: Commander): Promise<void> {
  const deadline = performance.now() + 8000
  const requestId = crypto.getRandomValues(new Uint32Array(1))[0] || 1
  const requestBytes = [0, 8, 16, 24].map(
    (shift) => (requestId >>> shift) & 0xff,
  )
  let operation = 1
  do {
    const response = await commander.sendCommand({
      command: HMK_Command.HE36_SETTINGS,
      payload: [operation, ...requestBytes],
      timeout: 1000,
    })
    if (
      response.byteLength !== 63 ||
      response.getUint8(1) !== operation ||
      response.getUint32(2, true) !== requestId
    ) {
      throw new Error("Invalid HE36 save response.")
    }
    const status = response.getUint8(0)
    if (status === 0) return
    if (status === 3) {
      throw new Error("Settings changed during the save. Try saving again.")
    }
    if (status !== 1) {
      throw new Error("The keyboard could not verify the onboard save.")
    }
    operation = 0
    await new Promise((resolve) => setTimeout(resolve, 50))
  } while (performance.now() < deadline)
  throw new Error("Timed out waiting for the keyboard to confirm the save.")
}

export const HE36_LED_CHANNEL_CAP = 32
export const HE36_LED_KEY_COUNT = 36
export const HE36_LED_BAR_COUNT = 5
export const HE36_PROFILE_NAME_BYTES = 24

export type RGB = [number, number, number]
export type HE36LedZone = "keys" | "bar"
export const he36LedCaps = [32, 64, 128, 256] as const
export type HE36LedCap = (typeof he36LedCaps)[number]
export type HE36LedCaps = Record<HE36LedZone, HE36LedCap>
export type HE36LedCapChange = { zone: HE36LedZone; cap: HE36LedCap }

export async function he36RgbBrightness(
  commander: Commander,
  change?: HE36LedCapChange,
): Promise<HE36LedCaps> {
  const step = change ? he36LedCaps.indexOf(change.cap) : 0
  if (step < 0) throw new RangeError("Invalid brightness cap.")
  const response = await commander.sendCommand({
    command: HMK_Command.HE36_RGB_BRIGHTNESS,
    payload: change ? [1, 1, change.zone === "keys" ? 0 : 1, step] : [1, 0],
  })
  if (response.getUint8(0) !== 1 || response.getUint8(1) !== 0)
    throw new Error("The keyboard rejected the brightness setting.")
  const keys = he36LedCaps[response.getUint8(2)]
  const bar = he36LedCaps[response.getUint8(3)]
  if (!keys || !bar) throw new Error("Invalid brightness response.")
  return { keys, bar }
}

export type HE36LightingPreferences = {
  capsIndicator: boolean
  capsColor?: RGB
  bedsideLamp?: boolean
  timeoutSeconds: number
  blankBoth: boolean
}
export type HE36LightingPolicy = HE36LightingPreferences & {
  hostCaps: boolean | null
  timedOut: boolean
}

export async function he36LightingPolicy(
  commander: Commander,
  change?: HE36LightingPreferences,
): Promise<HE36LightingPolicy> {
  const seconds = change?.timeoutSeconds ?? 0
  if (!Number.isInteger(seconds) || seconds < 0 || seconds > 86400)
    throw new RangeError("Enter a timeout from 0 to 86400 seconds.")
  const color = change?.capsColor
  const lamp = change?.bedsideLamp
  if (lamp !== undefined && (!color || typeof lamp !== "boolean"))
    throw new RangeError("Invalid bedside lamp settings.")
  if (
    color &&
    color.some(
      (value) =>
        !Number.isInteger(value) || value < 0 || value > HE36_LED_CHANNEL_CAP,
    )
  )
    throw new RangeError("Invalid Caps Lock indicator color.")
  const payload = change
    ? [
        lamp !== undefined ? 3 : color ? 2 : 1,
        1,
        Number(change.capsIndicator),
        Number(change.blankBoth),
        ...[0, 8, 16, 24].map((shift) => (seconds >>> shift) & 0xff),
        ...(color ?? []),
        ...(lamp !== undefined ? [Number(lamp)] : []),
      ]
    : [0, 1]
  const response = await commander.sendCommand({
    command: HMK_Command.HE36_LIGHTING_POLICY,
    payload,
  })
  if (
    response.byteLength !== 63 ||
    response.getUint8(0) !== 0 ||
    response.getUint8(1) !== 1
  )
    throw new Error("The keyboard could not return the lighting settings.")
  const flags = response.getUint8(2)
  const zone = response.getUint8(3)
  const timeoutSeconds = response.getUint32(4, true)
  if (flags > 1 || zone > 1 || timeoutSeconds > 86400)
    throw new Error("Invalid keyboard lighting settings.")
  const runtime = response.getUint8(9)
  const capsColor: RGB | undefined =
    runtime & 0x10
      ? [response.getUint8(10), response.getUint8(11), response.getUint8(12)]
      : undefined
  if (capsColor?.some((value) => value > HE36_LED_CHANNEL_CAP))
    throw new Error("Invalid Caps Lock indicator color response.")
  const lampValue = runtime & 0x20 ? response.getUint8(13) : undefined
  if (lampValue !== undefined && (lampValue > 1 || !capsColor))
    throw new Error("Invalid bedside lamp response.")
  if (lamp !== undefined && lampValue !== Number(lamp))
    throw new Error("The keyboard did not apply the bedside lamp setting.")
  return {
    capsIndicator: !!(flags & 1),
    bedsideLamp: lampValue === undefined ? undefined : lampValue === 1,
    capsColor,
    blankBoth: zone === 1,
    timeoutSeconds,
    hostCaps: runtime & 1 ? !!(response.getUint8(8) & 2) : null,
    timedOut: !!(runtime & 2),
  }
}

export const he36RgbFxOptions = [
  "Off",
  "Press depth",
  "Infection aura",
  "Racing gauge",
] as const
const KEY_PRESETS = 24
export function he36FxSlot(mode: number) {
  return mode === 255 ? KEY_PRESETS - 1 : mode
}
export type HE36RgbEffect = {
  mode: number
  speed: number
  reverse: boolean
  rainbow: boolean
  brightness: number
  color: RGB
  fx?: number
}
export type HE36RgbEffectStatus = HE36RgbEffect & {
  available: boolean
  fxByPreset: number[]
}

export function he36ColorHex(color: RGB) {
  return (
    "#" +
    color
      .map((channel) =>
        Math.round((channel * 255) / HE36_LED_CHANNEL_CAP)
          .toString(16)
          .padStart(2, "0"),
      )
      .join("")
  )
}

export function he36DeviceColor(hex: string): RGB {
  const channel = (offset: number) =>
    Math.round(
      (parseInt(hex.slice(offset, offset + 2), 16) * HE36_LED_CHANNEL_CAP) /
        255,
    )
  return [channel(1), channel(3), channel(5)]
}

const GET_COMMAND: Record<HE36LedZone, HMK_Command> = {
  keys: HMK_Command.HE36_GET_LED_KEYS,
  bar: HMK_Command.HE36_GET_LED_BAR,
}
const SET_COMMAND: Record<HE36LedZone, HMK_Command> = {
  keys: HMK_Command.HE36_SET_LED_KEYS,
  bar: HMK_Command.HE36_SET_LED_BAR,
}
const ZONE_LENGTH: Record<HE36LedZone, number> = {
  keys: HE36_LED_KEY_COUNT,
  bar: HE36_LED_BAR_COUNT,
}
const GET_MAX_COLORS = 19
const SET_MAX_COLORS = 20

function paletteSelector(
  { numProfiles }: KeyboardMetadata,
  profile: number,
  layer: number,
) {
  if (!Number.isInteger(profile) || profile < 0 || profile >= numProfiles) {
    throw new RangeError(`Invalid HE36 profile: ${profile}`)
  }
  if (!Number.isInteger(layer) || layer < 0 || layer > 2) {
    throw new RangeError(`Invalid HE36 LED layer: ${layer}`)
  }
  return profile | (layer << 4)
}

function assertRange(zone: HE36LedZone, offset: number, count: number) {
  if (
    !Number.isInteger(offset) ||
    !Number.isInteger(count) ||
    offset < 0 ||
    count < 1 ||
    offset + count > ZONE_LENGTH[zone]
  ) {
    throw new RangeError(`Invalid HE36 ${zone} LED range: ${offset}+${count}`)
  }
}

function assertStatus(response: DataView) {
  if (response.byteLength !== 63) {
    throw new Error("Invalid HE36 LED command response")
  }
  const status = response.getUint8(0)
  if (status !== 0) {
    const messages = ["ok", "bad request", "bad range", "disabled"]
    throw new Error(
      `HE36 LED command failed: ${messages[status] ?? `status ${status}`}`,
    )
  }
}

export async function getHE36LedColors(
  commander: Commander,
  metadata: KeyboardMetadata,
  zone: HE36LedZone,
  profile: number,
  layer = 0,
): Promise<RGB[]> {
  const selector = paletteSelector(metadata, profile, layer)
  const colors: RGB[] = []
  const length = ZONE_LENGTH[zone]
  for (let offset = 0; offset < length; offset += GET_MAX_COLORS) {
    const count = Math.min(GET_MAX_COLORS, length - offset)
    const response = await commander.sendCommand({
      command: GET_COMMAND[zone],
      payload: [selector, offset, count],
    })
    assertStatus(response)
    if (
      response.getUint8(1) !== selector ||
      response.getUint8(2) !== offset ||
      response.getUint8(3) !== count
    ) {
      throw new Error("HE36 LED response does not match the requested range")
    }
    for (let i = 0; i < count; i++) {
      const base = 4 + 3 * i
      colors.push([
        response.getUint8(base),
        response.getUint8(base + 1),
        response.getUint8(base + 2),
      ])
    }
  }
  return colors
}

export async function setHE36LedColors(
  commander: Commander,
  metadata: KeyboardMetadata,
  zone: HE36LedZone,
  profile: number,
  offset: number,
  colors: RGB[],
  layer = 0,
): Promise<void> {
  const selector = paletteSelector(metadata, profile, layer)
  assertRange(zone, offset, colors.length)
  for (let index = 0; index < colors.length; index += SET_MAX_COLORS) {
    const part = colors.slice(index, index + SET_MAX_COLORS)
    const payload = part.flatMap(([r, g, b]) => [r, g, b])
    if (
      payload.some(
        (value) => !Number.isInteger(value) || value < 0 || value > 255,
      )
    ) {
      throw new RangeError("RGB channels must be integers in the range 0..255")
    }
    const command = SET_COMMAND[zone]
    const batchOffset = offset + index
    const response = await commander.sendCommand({
      command,
      payload: [selector, batchOffset, part.length, ...payload],
    })
    assertStatus(response)
    if (
      response.getUint8(1) !== selector ||
      response.getUint8(2) !== batchOffset ||
      response.getUint8(3) !== part.length
    ) {
      throw new Error("HE36 LED response does not match the written range")
    }
  }
}

export async function he36MouseSpeed(
  commander: Commander,
  metadata: KeyboardMetadata,
  profile: number,
  speed?: number,
) {
  const selector = paletteSelector(metadata, profile, 0)
  if (
    speed !== undefined &&
    (!Number.isInteger(speed) || speed < 1 || speed > 16)
  ) {
    throw new RangeError("Invalid mouse movement settings.")
  }
  const response = await commander.sendCommand({
    command: HMK_Command.HE36_MOUSE_SPEED,
    payload: speed === undefined ? [selector, 0] : [selector, 1, speed],
  })
  const actual = response.getUint8(2)
  if (
    response.getUint8(0) !== 0 ||
    response.getUint8(1) !== selector ||
    actual < 1 ||
    actual > 16 ||
    (speed !== undefined && speed !== actual)
  ) {
    throw new Error("Keyboard did not confirm the mouse movement speed.")
  }
  return actual
}

export async function getHE36ScanStats(commander: Commander) {
  const response = await commander.sendCommand({
    command: HMK_Command.HE36_SCAN_STATS,
  })
  return {
    hz: response.getUint32(0, true),
    errors: response.getUint32(4, true),
    slowProfile: response.getUint8(8) === 1,
  }
}

function effectValues(effect: HE36RgbEffect) {
  return [
    effect.mode,
    effect.speed === 1.5 ? 6 : effect.speed,
    Number(effect.reverse),
    effect.brightness,
    ...effect.color,
  ]
}

export async function he36RgbEffect(
  commander: Commander,
  metadata: KeyboardMetadata,
  profile: number,
  zone: HE36LedZone,
  effect?: HE36RgbEffect,
): Promise<HE36RgbEffectStatus> {
  const selector = paletteSelector(metadata, profile, 0)
  const zoneId = zone === "keys" ? 0 : 1
  const settings = effect ? effectValues(effect) : []
  if (
    (effect !== undefined &&
      (effect.speed < 1 ||
        effect.speed > 5 ||
        (effect.speed === 1.5 && zone !== "bar"))) ||
    (effect?.fx !== undefined &&
      (zone !== "keys" ||
        !Number.isInteger(effect.fx) ||
        effect.fx < 0 ||
        effect.fx >= he36RgbFxOptions.length)) ||
    settings.some(
      (value) => !Number.isInteger(value) || value < 0 || value > 255,
    )
  ) {
    throw new RangeError("Invalid HE36 RGB settings.")
  }
  const response = await commander.sendCommand({
    command: HMK_Command.HE36_RGB_EFFECT,
    payload: [
      selector,
      zoneId,
      effect ? 1 : 0,
      ...settings,
      Number(effect?.rainbow ?? false),
      effect?.fx === undefined ? 0 : effect.fx + 1,
    ],
  })
  assertStatus(response)
  const [, , , mode, speed, reverse, brightness, r, g, b, ready, rainbow] =
    new Uint8Array(response.buffer, response.byteOffset, 12)
  const fxByPreset = Array.from(
    new Uint8Array(response.buffer, response.byteOffset + 12, KEY_PRESETS),
  )
  if (
    response.getUint8(1) !== selector ||
    response.getUint8(2) !== zoneId ||
    speed < 1 ||
    speed > (zone === "bar" ? 6 : 5) ||
    reverse > 1 ||
    brightness > 100 ||
    Math.max(r, g, b) > HE36_LED_CHANNEL_CAP ||
    ready > 1 ||
    rainbow > 1 ||
    fxByPreset.some((value) => value >= he36RgbFxOptions.length) ||
    (effect?.fx !== undefined && effect.fx !== fxByPreset[he36FxSlot(mode)]) ||
    (effect !== undefined && Number(effect.rainbow) !== rainbow) ||
    settings.some((value, index) => value !== response.getUint8(index + 3))
  ) {
    throw new Error("The keyboard did not confirm the RGB settings.")
  }
  return {
    mode,
    speed: speed === 6 ? 1.5 : speed,
    reverse: reverse === 1,
    rainbow: rainbow === 1,
    brightness,
    color: [r, g, b],
    available: ready === 1,
    fxByPreset,
  }
}

export async function he36ProfileName(
  commander: Commander,
  metadata: KeyboardMetadata,
  profile: number,
  name?: string,
): Promise<string> {
  const selector = paletteSelector(metadata, profile, 0)
  const bytes = name === undefined ? [] : [...new TextEncoder().encode(name)]
  if (
    bytes.length > HE36_PROFILE_NAME_BYTES ||
    bytes.some((byte) => byte < 0x20 || byte === 0x7f)
  ) {
    throw new RangeError("Enter a profile name of up to 24 UTF-8 bytes.")
  }
  const reply = await commander.sendCommand({
    command: HMK_Command.HE36_PROFILE_NAME,
    payload: [selector, name === undefined ? 0 : 1, bytes.length, ...bytes],
  })
  assertStatus(reply)
  const length = reply.getUint8(2)
  if (reply.getUint8(1) !== selector || length > HE36_PROFILE_NAME_BYTES) {
    throw new Error("Invalid profile name response.")
  }
  const confirmed = new TextDecoder("utf-8", {
    fatal: true,
    ignoreBOM: true,
  }).decode(new Uint8Array(reply.buffer, reply.byteOffset + 3, length))
  if (name !== undefined && confirmed !== name) {
    throw new Error("The keyboard did not confirm the profile name.")
  }
  return confirmed
}

export async function he36ActivateProfile(
  commander: Commander,
  metadata: KeyboardMetadata,
  profile: number,
) {
  const selector = paletteSelector(metadata, profile, 0)
  const reply = await commander.sendCommand({
    command: HMK_Command.HE36_SET_ACTIVE_PROFILE,
    payload: [selector],
  })
  assertStatus(reply)
  if (reply.getUint8(1) !== selector)
    throw new Error("The keyboard did not activate the profile.")
  return selector
}

export async function he36InputSuppression(
  commander: Commander,
  enabled?: boolean,
) {
  const reply = await commander.sendCommand({
    command: HMK_Command.HE36_INPUT_SUPPRESSION,
    payload: enabled === undefined ? [0] : [1, Number(enabled)],
  })
  assertStatus(reply)
  const actual = reply.getUint8(1)
  if (actual > 1 || (enabled !== undefined && actual !== Number(enabled))) {
    throw new Error("The keyboard did not confirm input suppression.")
  }
  return actual === 1
}
