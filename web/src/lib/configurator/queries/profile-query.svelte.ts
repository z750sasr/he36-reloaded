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

import {
  keyboardContext,
  type DuplicateProfileParams,
  type ResetProfileParams,
} from "$lib/keyboard"
import { Context, resource, type ResourceReturn } from "runed"
import { toast } from "svelte-sonner"
import { globalStateContext } from "../context.svelte"
import { actuationQueryContext } from "./actuation-query.svelte"
import { advancedKeysQueryContext } from "./advanced-keys-query.svelte"
import { calibrationQueryContext } from "./calibration.query.svelte"
import { gamepadQueryContext } from "./gamepad-query.svelte"
import { keymapQueryContext } from "./keymap-query.svelte"
import { macrosQueryContext } from "./macros-query.svelte"
import { optionsQueryContext } from "./options-query.svelte"
import { tickRateQueryContext } from "./tick-rate-query.svelte"

const PROFILE_REFETCH_INTERVAL = 1000

export class ProfileQuery {
  profile: ResourceReturn<number>
  names: ResourceReturn<string[]>
  switching = $state(false)

  #keyboard = keyboardContext.get()
  #globalState = globalStateContext.get()
  #lastActiveProfile: number | undefined
  #activationEpoch = 0
  #profile = $derived(this.#globalState.profile)

  #calibrationQuery = calibrationQueryContext.get()
  #optionsQuery = optionsQueryContext.get()
  #keymapQuery = keymapQueryContext.get()
  #actuationQuery = actuationQueryContext.get()
  #advancedKeysQuery = advancedKeysQueryContext.get()
  #gamepadQuery = gamepadQueryContext.get()
  #macrosQuery = macrosQueryContext.get()
  #tickRateQuery = tickRateQueryContext.get()

  constructor() {
    this.profile = resource(
      () => {},
      async (_, __, { signal }) => {
        const epoch = this.#activationEpoch
        try {
          if (this.switching) return this.#globalState.profile
          const active = await this.#keyboard.getProfile()
          signal.throwIfAborted()
          if (epoch !== this.#activationEpoch) return this.#globalState.profile
          if (
            active !== this.#lastActiveProfile &&
            active >= 0 &&
            active < this.#keyboard.metadata.numProfiles
          ) {
            this.#lastActiveProfile = active
            if (this.#globalState.profile !== active)
              this.#globalState.setProfile(active)
          }
          return active
        } finally {
          if (!signal.aborted)
            setTimeout(() => {
              if (!signal.aborted) this.profile.refetch()
            }, PROFILE_REFETCH_INTERVAL)
        }
      },
    )
    this.names = resource(
      () => this.#keyboard.metadata.he36ProfileNames,
      async (enabled, _, { signal }) => {
        if (!enabled) return []
        const names = await Promise.all(
          Array.from(
            { length: this.#keyboard.metadata.numProfiles },
            (_, i) => this.#keyboard.he36ProfileName?.(i) ?? "",
          ),
        )
        signal.throwIfAborted()
        return names
      },
    )
  }

  nameFor(profile: number) {
    return (
      this.names.current?.[profile] ||
      `Profile ${profile + Number(this.#keyboard.metadata.he36ProfileNames)}`
    )
  }

  async rename(profile: number, name: string) {
    if (!this.#keyboard.he36ProfileName)
      throw new Error("Profile names are unavailable.")
    const confirmed = await this.#keyboard.he36ProfileName(profile, name)
    if (!this.names.current) {
      await this.names.refetch()
      return
    }
    this.names.mutate(
      this.names.current.map((value, i) => (i === profile ? confirmed : value)),
    )
  }

  async select(profile: number) {
    const keyboard = this.#keyboard
    if (
      this.switching ||
      !Number.isInteger(profile) ||
      profile < 0 ||
      profile >= keyboard.metadata.numProfiles
    )
      return

    if (
      !keyboard.he36ActivateProfile ||
      !(keyboard.metadata.he36Foundation || keyboard.metadata.he36ProfileNames)
    ) {
      this.#globalState.setProfile(profile)
      return
    }

    this.switching = true
    this.#activationEpoch++
    try {
      const active = await keyboard.he36ActivateProfile(profile)
      this.#lastActiveProfile = active
      this.#globalState.setProfile(active)
      this.profile.mutate(active)
    } catch (error) {
      toast.error(String(error))
    } finally {
      this.switching = false
    }
  }

  refetchIfCurrent(profile: number) {
    if (this.#profile === profile) this.#refetchProfile()
  }

  #refetchProfile() {
    this.#keymapQuery.keymap.refetch()
    this.#actuationQuery.actuationMap.refetch()
    this.#advancedKeysQuery.advancedKeys.refetch()
    this.#macrosQuery.macros.refetch()
    this.#gamepadQuery.gamepadButtons.refetch()
    this.#gamepadQuery.gamepadOptions.refetch()
    this.#tickRateQuery.tickRate.refetch()
  }

  async factoryReset() {
    await this.#keyboard.factoryReset()
    if (this.#keyboard.metadata.he36ProfileNames) this.names.refetch()
    this.#refetchProfile()
    this.#calibrationQuery.calibration.refetch()
    this.#optionsQuery.options.refetch()
  }
  async resetProfile({ profile }: ResetProfileParams) {
    await this.#keyboard.resetProfile({ profile })
    if (this.#keyboard.metadata.he36ProfileNames) this.names.refetch()
    this.refetchIfCurrent(profile)
  }
  async duplicateProfile({ profile, srcProfile }: DuplicateProfileParams) {
    await this.#keyboard.duplicateProfile({ profile, srcProfile })
    this.refetchIfCurrent(profile)
  }
}

export const profileQueryContext = new Context<ProfileQuery>(
  "hmk-profile-query",
)
