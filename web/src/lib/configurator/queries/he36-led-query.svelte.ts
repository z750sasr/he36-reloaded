import { keyboardContext } from "$lib/keyboard"
import type {
  HE36LedZone,
  HE36RgbEffect,
  HE36RgbEffectStatus,
  RGB,
} from "$lib/libhmk/commands/he36-led"
import { Context, resource, type ResourceReturn } from "runed"
import { globalStateContext } from "../context.svelte"

type HE36LedPalette = {
  profile: number
  layer: number
  keys: RGB[]
  bar: RGB[]
}

type HE36Effects = { profile: number } & Record<
  HE36LedZone,
  HE36RgbEffectStatus
>

export class HE36LedQuery {
  palette: ResourceReturn<HE36LedPalette | null>
  effects: ResourceReturn<HE36Effects | null>
  layer = $state(0)

  #keyboard = keyboardContext.get()
  #state = globalStateContext.get()
  #profile = $derived(this.#state.profile)
  #supported = this.#keyboard.metadata.he36LedConfig

  constructor() {
    this.palette = resource(
      () =>
        this.#state.tab === "lighting"
          ? {
              profile: this.#profile,
              layer: this.layer,
            }
          : null,
      async (target, _, { signal }) => {
        if (!target) return null
        const { profile, layer } = target
        if (!this.#supported) {
          return {
            profile,
            layer,
            keys: Array.from(
              { length: this.#keyboard.metadata.numKeys },
              () => [24, 24, 24] as RGB,
            ),
            bar: Array.from({ length: 5 }, () => [32, 0, 0] as RGB),
          }
        }
        const keys = await this.#keyboard.getHE36LedColors({
          profile,
          zone: "keys",
          layer,
        })
        signal.throwIfAborted()
        const bar = await this.#keyboard.getHE36LedColors({
          profile,
          zone: "bar",
          layer: this.#keyboard.metadata.he36RgbEffects ? layer : 0,
        })
        signal.throwIfAborted()
        return { profile, layer, keys, bar }
      },
    )
    this.effects = resource(
      () => (this.#state.tab === "lighting" ? this.#profile : null),
      async (profile, _, { signal }) => {
        if (
          profile === null ||
          !this.#keyboard.metadata.he36RgbEffects ||
          !this.#keyboard.he36RgbEffect
        )
          return null
        const [keys, bar] = await Promise.all([
          this.#keyboard.he36RgbEffect(profile, "keys"),
          this.#keyboard.he36RgbEffect(profile, "bar"),
        ])
        signal.throwIfAborted()
        return { profile, keys, bar }
      },
    )
  }

  async set(
    zone: "keys" | "bar",
    offset: number,
    colors: RGB[],
    { profile, layer }: { profile: number; layer: number },
  ) {
    const current = this.palette.current
    if (
      current &&
      current.profile === profile &&
      current.layer === layer &&
      this.#profile === profile &&
      this.layer === layer
    ) {
      const next = {
        profile,
        layer,
        keys: [...current.keys],
        bar: [...current.bar],
      }
      const palette = next[zone]
      for (let i = 0; i < colors.length; i++) palette[offset + i] = colors[i]
      this.palette.mutate(next)
    }
    try {
      await this.#keyboard.setHE36LedColors({
        profile,
        zone,
        offset,
        colors,
        layer:
          zone === "keys" || this.#keyboard.metadata.he36RgbEffects ? layer : 0,
      })
    } catch (error) {
      this.palette.refetch()
      throw error
    }
  }

  async setEffect(profile: number, zone: HE36LedZone, effect: HE36RgbEffect) {
    const current = this.effects.current
    if (
      !this.#keyboard.he36RgbEffect ||
      !current ||
      current.profile !== profile
    ) {
      throw new Error("Read the current RGB effect settings first.")
    }
    try {
      const confirmed = await this.#keyboard.he36RgbEffect(
        profile,
        zone,
        effect,
      )
      const latest = this.effects.current
      if (latest?.profile === profile && this.#profile === profile) {
        this.effects.mutate({ ...latest, [zone]: confirmed })
      }
    } catch (error) {
      this.effects.refetch()
      throw error
    }
  }
}

export const he36LedQueryContext = new Context<HE36LedQuery>(
  "hmk-he36-led-query",
)
