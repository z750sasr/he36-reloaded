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

import { uint8Schema, uint16Schema } from "$lib/integer"
import z from "zod"

export enum HMK_Command {
  FIRMWARE_VERSION = 0,
  REBOOT,
  BOOTLOADER,
  FACTORY_RESET,
  RECALIBRATE,
  ANALOG_INFO,
  GET_CALIBRATION,
  SET_CALIBRATION,
  GET_PROFILE,
  GET_OPTIONS,
  SET_OPTIONS,
  RESET_PROFILE,
  DUPLICATE_PROFILE,
  GET_METADATA,
  GET_SERIAL,
  SAVE_CALIBRATION_THRESHOLD,

  GET_KEYMAP = 128,
  SET_KEYMAP,
  GET_ACTUATION_MAP,
  SET_ACTUATION_MAP,
  GET_ADVANCED_KEYS,
  SET_ADVANCED_KEYS,
  GET_TICK_RATE,
  SET_TICK_RATE,
  GET_GAMEPAD_BUTTONS,
  SET_GAMEPAD_BUTTONS,
  GET_GAMEPAD_OPTIONS,
  SET_GAMEPAD_OPTIONS,
  GET_MACROS,
  SET_MACROS,

  HE36_GET_LED_KEYS = 0x90,
  HE36_SET_LED_KEYS = 0x91,
  HE36_GET_LED_BAR = 0x92,
  HE36_SET_LED_BAR = 0x93,
  HE36_SETTINGS = 0x94,
  HE36_MOUSE_SPEED = 0x95,
  HE36_SCAN_STATS = 0x96,
  HE36_USB_POLLING = 0x97,
  HE36_CALIBRATION_THRESHOLD = 0x98,
  HE36_ADAPTIVE_CALIBRATION = 0xa5,
  HE36_RGB_BRIGHTNESS = 0xa6,
  HE36_TRANSPORT_DIAGNOSTICS = 0xa7,
  HE36_USB_STATUS_PAGES = 0xa8,
  HE36_LIGHTING_POLICY = 0xa9,
  // The application and recovery device use separate protocols.
  HE36_SCAN_TELEMETRY = 0xa0,
  HE36_ENTER_RECOVERY = 0x99,
  HE36_RGB_EFFECT = 0x9a,
  HE36_PROFILE_NAME = 0x9b,
  HE36_INPUT_SUPPRESSION = 0x9c,
  HE36_SET_ACTIVE_PROFILE = 0x9d,
  HE36_ADC_TUNING = 0x9e,
  // eslint-disable-next-line @typescript-eslint/no-duplicate-enum-values -- Recovery uses a separate protocol.
  HE36_UPDATE_BEGIN = 0xa0,
  HE36_UPDATE_WRITE = 0xa1,
  HE36_UPDATE_FINISH = 0xa2,
  HE36_UPDATE_INFO = 0xa3,
  HE36_UPDATE_RESTART = 0xa4,

  UNKNOWN = 255,
}

export const HMK_RAW_HID_EP_SIZE = 64

export const hmkAnalogInfoSchema = z.object({
  adcValue: uint16Schema,
  distance: uint8Schema,
})

export type HMK_AnalogInfo = z.infer<typeof hmkAnalogInfoSchema>
