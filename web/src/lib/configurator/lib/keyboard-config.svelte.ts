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

import type { Keyboard } from "$lib/keyboard"
import { keyboardConfigSchema } from "$lib/keyboard/config"
import { latestFirmwareVersion } from "$lib/libhmk"
import { HMK_AKType } from "$lib/libhmk/advanced-keys"
import { Keycode, MO_GET_LAYER, PF_GET_PROFILE } from "$lib/libhmk/keycodes"
import { HMK_MACRO_NODE_NONE } from "$lib/libhmk/macro"
import { SvelteDate } from "svelte/reactivity"

export class KeyboardConfig {
  #keyboard: Keyboard
  #onChange: (profile: number) => void

  constructor(keyboard: Keyboard, onChange: (profile: number) => void) {
    this.#keyboard = keyboard
    this.#onChange = onChange
  }

  #schema = keyboardConfigSchema.superRefine((val, ctx) => {
    const {
      vendorId,
      productId,
      numLayers,
      numKeys,
      numAdvancedKeys,
      numMacroNodes,
      numDynamicKeystrokeMaxBindings,
    } = this.#keyboard.metadata
    const {
      metadata,
      profile: { keymap, actuationMap, advancedKeys, macros, gamepadButtons },
    } = val

    if (
      metadata.version > this.#keyboard.version ||
      metadata.version > latestFirmwareVersion(this.#keyboard.metadata)
    ) {
      ctx.addIssue({
        code: "custom",
        message: "Unsupported firmware version",
      })
      return
    }

    if (metadata.vendorId !== vendorId || metadata.productId !== productId) {
      ctx.addIssue({
        code: "custom",
        message: "The keyboard does not match the configuration",
      })
      return
    }

    if (keymap !== undefined) {
      if (keymap.length !== numLayers) {
        ctx.addIssue({
          code: "custom",
          message: `Expected keymap to have exactly ${numLayers} layers.`,
        })
      }
      if (keymap.some((layer) => layer.length !== numKeys)) {
        ctx.addIssue({
          code: "custom",
          message: `Expected ${numKeys} keys for each keymap layer`,
        })
      }
    }

    if (actuationMap !== undefined && actuationMap.length !== numKeys) {
      ctx.addIssue({
        code: "custom",
        message: `Expected actuation map to have exactly ${numKeys} entries.`,
      })
    }

    if (advancedKeys !== undefined) {
      if (advancedKeys.length !== numAdvancedKeys) {
        ctx.addIssue({
          code: "custom",
          message: `Expected advanced keys to have exactly ${numAdvancedKeys} entries.`,
        })
      }
      if (
        advancedKeys.some(
          ({ action }) =>
            action.type === HMK_AKType.DYNAMIC_KEYSTROKE &&
            (action.keycodes.length !== numDynamicKeystrokeMaxBindings ||
              action.bitmap.length !== numDynamicKeystrokeMaxBindings),
        )
      ) {
        ctx.addIssue({
          code: "custom",
          message: `Expected dynamic keystroke to have exactly ${numDynamicKeystrokeMaxBindings} bindings.`,
        })
      }
    }

    if (macros !== undefined && macros.length !== numMacroNodes) {
      ctx.addIssue({
        code: "custom",
        message: `Expected macros to have exactly ${numMacroNodes} entries.`,
      })
    }

    if (gamepadButtons !== undefined && gamepadButtons.length !== numKeys) {
      ctx.addIssue({
        code: "custom",
        message: `Expected gamepad buttons to have exactly ${numKeys} entries.`,
      })
    }
  })

  #checkSlot(profile: number) {
    if (
      !Number.isInteger(profile) ||
      profile < 0 ||
      profile >= this.#keyboard.metadata.numProfiles
    )
      throw new RangeError("This keyboard does not have the selected profile.")
  }

  async getConfig(profile: number) {
    this.#checkSlot(profile)
    const version = this.#keyboard.version
    const { vendorId, productId } = this.#keyboard.metadata

    return this.#schema.parse({
      timestamp: new SvelteDate().toISOString(),
      metadata: { version, vendorId, productId },
      profile: {
        keymap: await this.#keyboard.getKeymap({ profile }),
        actuationMap: await this.#keyboard.getActuationMap({ profile }),
        advancedKeys: await this.#keyboard.getAdvancedKeys({ profile }),
        macros: await this.#keyboard.getMacros({ profile }),
        gamepadButtons: await this.#keyboard.getGamepadButtons({ profile }),
        gamepadOptions: await this.#keyboard.getGamepadOptions({ profile }),
        tickRate: await this.#keyboard.getTickRate({ profile }),
      },
    })
  }

  async setConfig(profile: number, config: unknown) {
    this.#checkSlot(profile)
    const {
      profile: {
        keymap,
        actuationMap,
        advancedKeys,
        macros,
        gamepadButtons,
        gamepadOptions,
        tickRate,
      },
    } = this.#schema.parse(config)
    // Boards with the same firmware version can advertise different slot counts.
    const { numKeys, numLayers, numMacroNodes, numProfiles } =
      this.#keyboard.metadata
    const invalidNode = (index: number) =>
      index !== HMK_MACRO_NODE_NONE && index >= numMacroNodes
    const unavailable = (code: number) =>
      (code >= Keycode.SP_PF_MIN &&
        code <= Keycode.SP_PF_MAX &&
        PF_GET_PROFILE(code) >= numProfiles) ||
      (code >= Keycode.SP_MO_MIN &&
        code <= Keycode.SP_MO_MAX &&
        MO_GET_LAYER(code) >= numLayers)
    if (
      keymap?.some((layer) => layer.some(unavailable)) ||
      macros?.some(
        ({ keycode, next }) => unavailable(keycode) || invalidNode(next),
      ) ||
      advancedKeys?.some(({ layer, key, action }) => {
        if (action.type === HMK_AKType.NONE) return false
        if (layer >= numLayers || key >= numKeys) return true
        switch (action.type) {
          case HMK_AKType.NULL_BIND:
            return action.secondaryKey >= numKeys
          case HMK_AKType.MACRO:
            return invalidNode(action.head)
          case HMK_AKType.DYNAMIC_KEYSTROKE:
            return action.keycodes.some(unavailable)
          case HMK_AKType.TAP_HOLD:
            return (
              unavailable(action.tapKeycode) || unavailable(action.holdKeycode)
            )
          case HMK_AKType.TOGGLE:
            return unavailable(action.keycode)
          default:
            return false
        }
      })
    ) {
      throw new RangeError(
        "A binding targets an unavailable profile, layer, key, or macro. No changes were applied.",
      )
    }
    try {
      if (keymap !== undefined) {
        // Stop immediately if the keyboard rejects a layer, e.g. when the
        // unsaved edit cache is full. Never queue the rest of the import.
        for (const [layer, data] of keymap.entries()) {
          await this.#keyboard.setKeymap({ profile, layer, offset: 0, data })
        }
      }

      if (actuationMap !== undefined) {
        await this.#keyboard.setActuationMap({
          profile,
          offset: 0,
          data: actuationMap,
        })
      }

      if (advancedKeys !== undefined) {
        await this.#keyboard.setAdvancedKeys({
          profile,
          offset: 0,
          data: advancedKeys,
        })
      }

      if (macros !== undefined) {
        await this.#keyboard.setMacros({ profile, offset: 0, data: macros })
      }

      if (gamepadButtons !== undefined) {
        await this.#keyboard.setGamepadButtons({
          profile,
          offset: 0,
          data: gamepadButtons,
        })
      }

      if (gamepadOptions !== undefined) {
        await this.#keyboard.setGamepadOptions({
          profile,
          data: gamepadOptions,
        })
      }

      if (tickRate !== undefined) {
        await this.#keyboard.setTickRate({ profile, data: tickRate })
      }
    } finally {
      // A full edit cache can reject one packet after earlier writes succeeded.
      this.#onChange(profile)
    }
  }
}
