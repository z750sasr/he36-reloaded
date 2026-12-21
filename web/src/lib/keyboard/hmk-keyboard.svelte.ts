/*
 * This program is free software: you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free Software
 * Foundation, either version 3 of the License, or (at your option) any later
 * version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE. See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program. If not, see <https://www.gnu.org/licenses/>.
 */

import { displayUInt16 } from "$lib/integer"
import { HMK_FIRMWARE_MIN_VERSION } from "$lib/libhmk"
import { HMK_Command } from "$lib/libhmk/commands"
import {
  getActuationMap,
  setActuationMap,
} from "$lib/libhmk/commands/actuation-map"
import {
  getAdvancedKeys,
  setAdvancedKeys,
} from "$lib/libhmk/commands/advanced-keys"
import { analogInfo } from "$lib/libhmk/commands/analog-info"
import { bootloader } from "$lib/libhmk/commands/bootloader"
import {
  getCalibration,
  recalibrate,
  saveCalibrationThreshold,
  setCalibration,
} from "$lib/libhmk/commands/calibration"
import { factoryReset } from "$lib/libhmk/commands/factory-reset"
import { firmwareVersion } from "$lib/libhmk/commands/firmware-version"
import {
  getGamepadButtons,
  setGamepadButtons,
} from "$lib/libhmk/commands/gamepad-buttons"
import {
  getGamepadOptions,
  setGamepadOptions,
} from "$lib/libhmk/commands/gamepad-options"
import {
  he36AdcTuning,
  type HE36AdcTuning,
} from "$lib/libhmk/commands/he36-adc-tuning"
import { HE36Calibration } from "$lib/libhmk/commands/he36-calibration"
import {
  he36Diagnostics,
  he36UsbStatus,
} from "$lib/libhmk/commands/he36-diagnostics"
import {
  getHE36LedColors,
  getHE36ScanStats,
  he36ActivateProfile,
  he36InputSuppression,
  he36LightingPolicy,
  he36MouseSpeed,
  he36ProfileName,
  he36RgbBrightness,
  he36RgbEffect,
  saveHE36Settings,
  setHE36LedColors,
  type HE36LedCapChange,
  type HE36LedZone,
  type HE36LightingPolicy,
  type HE36LightingPreferences,
  type HE36RgbEffect,
} from "$lib/libhmk/commands/he36-led"
import {
  he36Polling,
  type HE36PollingRate,
} from "$lib/libhmk/commands/he36-polling"
import { getKeymap, setKeymap } from "$lib/libhmk/commands/keymap"
import { getMacros, setMacros } from "$lib/libhmk/commands/macros"
import { getMetadata } from "$lib/libhmk/commands/metadata"
import { getOptions, setOptions } from "$lib/libhmk/commands/options"
import {
  duplicateProfile,
  getProfile,
  resetProfile,
} from "$lib/libhmk/commands/profile"
import { reboot } from "$lib/libhmk/commands/reboot"
import { getSerial } from "$lib/libhmk/commands/serial"
import { getTickRate, setTickRate } from "$lib/libhmk/commands/tick-rate"
import { displayVersion } from "$lib/utils"
import type {
  DuplicateProfileParams,
  GetActuationMapParams,
  GetAdvancedKeysParams,
  GetGamepadButtonsParams,
  GetGamepadOptionsParams,
  GetHE36LedColorsParams,
  GetKeymapParams,
  GetMacrosParams,
  GetTickRateParams,
  Keyboard,
  ResetProfileParams,
  SetActuationMapParams,
  SetAdvancedKeysParams,
  SetCalibrationParams,
  SetGamepadButtonsParams,
  SetGamepadOptionsParams,
  SetHE36LedColorsParams,
  SetKeymapParams,
  SetMacrosParams,
  SetOptionsParams,
  SetTickRateParams,
} from "."
import { Commander } from "./commander"
import type { KeyboardMetadata } from "./metadata"

type HMKKeyboardProps = {
  id: string
  serial: string
  version: number
  metadata: KeyboardMetadata
  commander: Commander
  onDisconnect?: (keyboard: Keyboard) => void
}

class HMKKeyboard implements Keyboard {
  id: string
  readonly serial: string
  demo = false
  he36LightingPending = $state(false)
  #initialLightingPolicy?: Promise<HE36LightingPolicy | undefined>
  version: number
  metadata: KeyboardMetadata
  commander: Commander
  onDisconnect?: (keyboard: Keyboard) => void

  constructor({
    id,
    serial,
    version,
    metadata,
    commander,
    onDisconnect,
  }: HMKKeyboardProps) {
    this.id = id
    this.serial = serial
    this.version = version
    this.metadata = metadata
    this.commander = commander
    this.onDisconnect = onDisconnect
    if (metadata.he36LightingPolicy)
      this.#initialLightingPolicy = he36LightingPolicy(commander).catch(
        () => undefined,
      )
    navigator.hid.addEventListener("disconnect", this.#handleDisconnect)
  }

  #handleDisconnect = (event: HIDConnectionEvent) => {
    if (event.device === this.commander.hidDevice) {
      void this.disconnect().catch(console.error)
    }
  }

  async #closeConnection(forgetPermission: boolean) {
    navigator.hid.removeEventListener("disconnect", this.#handleDisconnect)
    try {
      await this.commander.clear()
      if (this.commander.hidDevice.opened) {
        await this.commander.hidDevice.close()
      }
      if (forgetPermission) await this.commander.hidDevice.forget()
    } finally {
      this.onDisconnect?.(this)
    }
  }
  disconnect() {
    return this.#closeConnection(false)
  }
  forget() {
    return this.#closeConnection(true)
  }

  reboot() {
    return reboot(this.commander)
  }
  bootloader() {
    return bootloader(this.commander)
  }
  factoryReset() {
    return factoryReset(this.commander)
  }
  recalibrate() {
    return recalibrate(this.commander)
  }
  analogInfo() {
    return analogInfo(this.commander, this.metadata)
  }
  getCalibration() {
    return getCalibration(this.commander)
  }
  setCalibration(params: SetCalibrationParams) {
    return setCalibration(this.commander, params)
  }
  getProfile() {
    return getProfile(this.commander)
  }
  getOptions() {
    return getOptions(this.commander)
  }
  setOptions(params: SetOptionsParams) {
    return setOptions(this.commander, params)
  }
  resetProfile(params: ResetProfileParams) {
    return resetProfile(this.commander, params)
  }
  duplicateProfile(params: DuplicateProfileParams) {
    return duplicateProfile(this.commander, params)
  }
  saveCalibrationThreshold() {
    return saveCalibrationThreshold(this.commander)
  }

  getKeymap(params: GetKeymapParams) {
    return getKeymap(this.commander, this.metadata, params)
  }
  setKeymap(params: SetKeymapParams) {
    return setKeymap(this.commander, params)
  }
  getActuationMap(params: GetActuationMapParams) {
    return getActuationMap(this.commander, this.metadata, params)
  }
  setActuationMap(params: SetActuationMapParams) {
    return setActuationMap(this.commander, params)
  }
  getAdvancedKeys(params: GetAdvancedKeysParams) {
    return getAdvancedKeys(this.version, this.commander, this.metadata, params)
  }
  setAdvancedKeys(params: SetAdvancedKeysParams) {
    return setAdvancedKeys(this.version, this.commander, this.metadata, params)
  }
  getTickRate(params: GetTickRateParams) {
    return getTickRate(this.commander, params)
  }
  setTickRate(params: SetTickRateParams) {
    return setTickRate(this.commander, params)
  }
  getGamepadButtons(params: GetGamepadButtonsParams) {
    return getGamepadButtons(this.commander, this.metadata, params)
  }
  setGamepadButtons(params: SetGamepadButtonsParams) {
    return setGamepadButtons(this.commander, params)
  }
  getGamepadOptions(params: GetGamepadOptionsParams) {
    return getGamepadOptions(this.commander, params)
  }
  setGamepadOptions(params: SetGamepadOptionsParams) {
    return setGamepadOptions(this.commander, params)
  }
  async saveOnboardSettings() {
    if (!this.metadata.he36PersistentSettings) {
      throw new Error("This keyboard does not support onboard save.")
    }
    await saveHE36Settings(this.commander)
    this.he36LightingPending = false
  }
  getHE36LedColors({ profile, zone, layer = 0 }: GetHE36LedColorsParams) {
    if (!this.metadata.he36LedConfig) {
      throw new Error("This keyboard does not support HE36 LED configuration")
    }
    return getHE36LedColors(this.commander, this.metadata, zone, profile, layer)
  }

  he36UsbStatus() {
    return he36UsbStatus(this.commander)
  }

  he36Diagnostics() {
    return he36Diagnostics(this.commander)
  }

  async he36LightingPolicy(change?: HE36LightingPreferences) {
    const initial = this.#initialLightingPolicy
    this.#initialLightingPolicy = undefined
    if (!change && initial) {
      const settings = await initial
      if (settings) return settings
    }
    const settings = await he36LightingPolicy(this.commander, change)
    if (change) this.he36LightingPending = true
    return settings
  }

  he36RgbBrightness(change?: HE36LedCapChange) {
    return he36RgbBrightness(this.commander, change)
  }

  he36RgbEffect(profile: number, zone: HE36LedZone, effect?: HE36RgbEffect) {
    return he36RgbEffect(this.commander, this.metadata, profile, zone, effect)
  }

  he36ProfileName(profile: number, name?: string) {
    return he36ProfileName(this.commander, this.metadata, profile, name)
  }

  he36ActivateProfile(profile: number) {
    return he36ActivateProfile(this.commander, this.metadata, profile)
  }

  he36InputSuppression(enabled?: boolean) {
    return he36InputSuppression(this.commander, enabled)
  }
  setHE36LedColors({
    profile,
    zone,
    offset,
    colors,
    layer = 0,
  }: SetHE36LedColorsParams) {
    if (!this.metadata.he36LedConfig) {
      throw new Error("This keyboard does not support HE36 LED configuration")
    }
    return setHE36LedColors(
      this.commander,
      this.metadata,
      zone,
      profile,
      offset,
      colors,
      layer,
    )
  }
  getMouseSpeed(profile: number) {
    return he36MouseSpeed(this.commander, this.metadata, profile)
  }
  setMouseSpeed(profile: number, speed: number) {
    return he36MouseSpeed(this.commander, this.metadata, profile, speed)
  }
  getScanStats() {
    return getHE36ScanStats(this.commander)
  }
  async calibrationThreshold(key: number, span?: number) {
    const max = (1 << this.metadata.adcResolution) - 1
    if (
      !this.metadata.he36Foundation ||
      !Number.isInteger(key) ||
      key < 0 ||
      key >= this.metadata.numKeys ||
      (span !== undefined &&
        (!Number.isInteger(span) || span < 0 || span > max))
    )
      throw new Error("Invalid HE36 calibration threshold.")
    const response = await this.commander.sendCommand({
      command: HMK_Command.HE36_CALIBRATION_THRESHOLD,
      payload: span === undefined ? [0, key] : [1, key, span & 255, span >> 8],
    })
    if (response.getUint8(0) || response.getUint8(1) !== key)
      throw new Error("Keyboard rejected the threshold.")
    const saved = response.getUint16(2, true)
    return saved & 0x8000 ? saved & max : 0
  }

  adaptiveCalibration() {
    return new HE36Calibration(this.commander)
  }

  async enterRecovery() {
    if (!this.metadata.he36Foundation)
      throw new Error("Recovery is unavailable.")
    const response = await this.commander.sendCommand({
      command: HMK_Command.HE36_ENTER_RECOVERY,
    })
    if (response.getUint8(0))
      throw new Error("Keyboard rejected recovery mode.")
  }

  usbPolling(rate?: HE36PollingRate) {
    return he36Polling(this.commander, rate)
  }
  he36AdcTuning(tuning?: HE36AdcTuning) {
    if (!this.metadata.he36AdcTuning) {
      throw new Error("This firmware does not support ADC timing tests.")
    }
    return he36AdcTuning(this.commander, tuning)
  }
  getMacros(params: GetMacrosParams) {
    return getMacros(this.version, this.commander, this.metadata, params)
  }
  setMacros(params: SetMacrosParams) {
    return setMacros(this.version, this.commander, params)
  }
}

export async function connect(
  device: HIDDevice,
  onDisconnect?: (keyboard: Keyboard) => void,
): Promise<Keyboard> {
  const commander = new Commander(device)
  try {
    if (!device.opened) await device.open()

    const version = await firmwareVersion(commander)
    if (version < HMK_FIRMWARE_MIN_VERSION) {
      throw new Error(
        `Device firmware version ${displayVersion(version)} is outdated. Please update the firmware to ${displayVersion(HMK_FIRMWARE_MIN_VERSION)} or later.`,
      )
    }

    const serial = await getSerial(commander)
    const metadata = await getMetadata(commander)
    return new HMKKeyboard({
      id: `${displayUInt16(commander.hidDevice.vendorId)}-${displayUInt16(commander.hidDevice.productId)}-${serial}`,
      serial,
      version,
      metadata,
      commander,
      onDisconnect,
    })
  } catch (err) {
    await commander.clear()
    if (device.opened) await device.close().catch(console.error)
    throw err
  }
}
