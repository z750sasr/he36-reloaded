<script lang="ts">
  import ChevronDownIcon from "@lucide/svelte/icons/chevron-down"
  import KeyboardIcon from "@lucide/svelte/icons/keyboard"
  import LightbulbIcon from "@lucide/svelte/icons/lightbulb"
  import PaletteIcon from "@lucide/svelte/icons/palette"
  import RefreshCwIcon from "@lucide/svelte/icons/refresh-cw"
  import SlidersHorizontalIcon from "@lucide/svelte/icons/sliders-horizontal"
  import AreaSelect from "$lib/components/area-select.svelte"
  import FixedScrollArea from "$lib/components/fixed-scroll-area.svelte"
  import { KeyboardEditorKeyboard } from "$lib/components/keyboard-editor"
  import * as KeycodeButton from "$lib/components/keycode-button"
  import LayerSelect from "$lib/components/layer-select.svelte"
  import { Button } from "$lib/components/ui/button"
  import { keyboardContext } from "$lib/keyboard"
  import { getKeycodeMetadata } from "$lib/keycodes"
  import {
    HE36_LED_BAR_COUNT,
    he36ColorHex,
    he36DeviceColor,
    he36LedCaps,
    type HE36LedCap,
    type HE36LedCaps,
    type HE36LedZone,
  } from "$lib/libhmk/commands/he36-led"
  import { Toggle } from "bits-ui"
  import { untrack } from "svelte"
  import { SvelteSet } from "svelte/reactivity"
  import { displayLayoutContext, globalStateContext } from "../context.svelte"
  import { he36LedQueryContext } from "../queries/he36-led-query.svelte"
  import { keymapQueryContext } from "../queries/keymap-query.svelte"
  import { profileQueryContext } from "../queries/profile-query.svelte"
  import ColorPicker from "./color-picker.svelte"
  import LightingPolicy from "./lighting-policy.svelte"
  import RgbEffectControls from "./rgb-effect-controls.svelte"

  const keyboard = keyboardContext.get()
  const {
    numKeys,
    he36PersistentSettings,
    he36LayerRgb,
    he36RgbEffects,
    he36RainbowEffects,
    he36RgbFx,
    he36LightbarHalfSpeed,
    he36RgbBrightnessExperiment,
    he36RgbBrightnessPersistent,
  } = keyboard.metadata
  const { he36Reference } = displayLayoutContext.get()
  const { profile, tab } = $derived(globalStateContext.get())
  const query = he36LedQueryContext.get()
  const profiles = profileQueryContext.get()
  const keymapQuery = keymapQueryContext.get()
  const { current: keymap } = $derived(keymapQuery.keymap)
  const {
    current: palette,
    loading,
    error: readError,
  } = $derived(query.palette)
  const {
    current: effects,
    loading: loadingEffects,
    error: effectError,
  } = $derived(query.effects)
  const selectedKeys = new SvelteSet<number>()
  const selectedBar = new SvelteSet<number>()
  let keyPaint = $state("#ffffff")
  let barPaint = $state("#ffffff")
  let editKeys = $state(false)
  let editBar = $state(false)
  let applying = $state(false)
  let error = $state("")
  const paletteReady = $derived(
    palette?.profile === profile && palette?.layer === query.layer,
  )
  const matchingEffects = $derived(
    effects?.profile === profile ? effects : null,
  )
  const keysCustomActive = $derived(
    query.layer > 0 ||
      matchingEffects?.keys.mode === 0 ||
      matchingEffects?.keys.available === false,
  )
  const barCustomActive = $derived(
    query.layer > 0 ||
      matchingEffects?.bar.mode === 0 ||
      matchingEffects?.bar.available === false,
  )
  const showKeys = $derived(!he36RgbEffects || keysCustomActive || editKeys)
  const showBar = $derived(!he36RgbEffects || barCustomActive || editBar)

  $effect(() => {
    if (profile >= 0 && query.layer >= 0) {
      selectedKeys.clear()
      selectedBar.clear()
      editKeys = false
      editBar = false
    }
  })

  const lightingZones = ["keys", "bar"] as const
  let brightnessCaps = $state<HE36LedCaps | null>(null)
  let brightnessBusy = $state(false)
  let brightnessError = $state("")

  async function loadBrightnessCaps() {
    if (
      !he36RgbBrightnessExperiment ||
      !keyboard.he36RgbBrightness ||
      brightnessBusy
    )
      return
    brightnessBusy = true
    brightnessError = ""
    try {
      brightnessCaps = await keyboard.he36RgbBrightness()
    } catch (error) {
      brightnessError = String(error)
    } finally {
      brightnessBusy = false
    }
  }

  $effect(() => {
    if (tab === "lighting" && he36RgbBrightnessExperiment)
      untrack(() => void loadBrightnessCaps())
  })

  async function setBrightnessCap(zone: HE36LedZone, cap: HE36LedCap) {
    if (!keyboard.he36RgbBrightness || !brightnessCaps || brightnessBusy) return
    brightnessBusy = true
    brightnessError = ""
    try {
      brightnessCaps = await keyboard.he36RgbBrightness({ zone, cap })
    } catch (error) {
      brightnessError = String(error)
    } finally {
      brightnessBusy = false
    }
  }

  async function applyColor(zone: "keys" | "bar") {
    const selected = zone === "keys" ? selectedKeys : selectedBar
    if (selected.size === 0 || applying || !paletteReady) return
    const target = { profile, layer: query.layer }
    error = ""
    applying = true
    const color = he36DeviceColor(zone === "keys" ? keyPaint : barPaint)
    const runs: number[][] = []
    for (const index of [...selected].sort((a, b) => a - b)) {
      const run = runs.at(-1)
      if (run && run[0] + run.length === index) run.push(index)
      else runs.push([index])
    }
    try {
      for (const run of runs) {
        await query.set(
          zone,
          run[0],
          run.map(() => color),
          target,
        )
      }
      if (zone === "keys") selectedKeys.clear()
      else selectedBar.clear()
    } catch (err) {
      error = String(err)
    } finally {
      applying = false
    }
  }

  function keycodeLabel(keycode: number | undefined) {
    return keycode === undefined
      ? "—"
      : getKeycodeMetadata(keycode, keyboard.metadata).name
  }

  function foreground(hex: string) {
    const channels = [1, 3, 5].map((offset) => {
      const value = parseInt(hex.slice(offset, offset + 2), 16) / 255
      return value <= 0.04045 ? value / 12.92 : ((value + 0.055) / 1.055) ** 2.4
    })
    const luminance =
      0.2126 * channels[0] + 0.7152 * channels[1] + 0.0722 * channels[2]
    return luminance > 0.179 ? "#000" : "#fff"
  }

  function keyColor(key: number) {
    return he36ColorHex(palette?.keys[key] ?? [0, 0, 0])
  }

  function barColor(index: number) {
    return he36ColorHex(palette?.bar[index] ?? [0, 0, 0])
  }
</script>

<FixedScrollArea class="h-full">
  <div
    class="device-workspace mx-auto grid max-w-6xl gap-5 px-4 pt-3 pb-8 sm:px-6"
  >
    <header class="workspace-banner">
      <div class="flex items-start gap-4">
        <span class="workspace-icon"
          ><LightbulbIcon class="size-5" aria-hidden="true" /></span
        >
        <div class="min-w-0 space-y-1">
          <h2 class="text-2xl font-semibold tracking-tight sm:text-3xl">
            Lighting
          </h2>
          <p class="text-sm leading-relaxed text-muted-foreground">
            {#if he36PersistentSettings}
              Use <strong>Save to keyboard</strong> to keep lighting changes after
              power-off.
            {:else}
              Lighting colors reset when the keyboard loses power.
            {/if}
          </p>
        </div>
      </div>
      <div class="flex min-w-0 flex-wrap items-center gap-2">
        <span
          class="max-w-full rounded-md border bg-card px-3 py-2 text-sm wrap-anywhere"
        >
          <strong>{profiles.nameFor(profile)}</strong>
        </span>
        {#if he36LayerRgb}
          <LayerSelect bind:layer={query.layer} numLayers={3} />
        {/if}
        <Button
          variant="outline"
          size="sm"
          disabled={applying}
          onclick={() => {
            query.palette.refetch()
            if (he36RgbEffects) query.effects.refetch()
          }}
        >
          <RefreshCwIcon aria-hidden="true" /> Refresh
        </Button>
      </div>
    </header>

    {#if error}
      <p
        class="rounded-lg border border-destructive/30 bg-destructive/5 p-3 text-sm wrap-anywhere text-destructive"
        role="alert"
      >
        {error}
      </p>
    {/if}

    {#if he36RgbEffects && query.layer === 0}
      {#if effectError}
        <div class="flex flex-wrap items-center gap-3">
          <p class="text-sm text-destructive" role="alert">
            Could not read effect settings. {String(effectError)}
          </p>
          <Button
            variant="outline"
            size="sm"
            onclick={() => query.effects.refetch()}
          >
            Retry effects
          </Button>
        </div>
      {:else if loadingEffects || effects?.profile !== profile}
        <p
          class="workspace-panel p-4 text-sm text-muted-foreground"
          role="status"
        >
          Reading the profile’s RGB effects…
        </p>
      {:else}
        {#if !effects.keys.available || !effects.bar.available}
          <p class="text-sm text-destructive" role="status">
            The keyboard could not verify its effect code. It is using saved
            custom colors.
          </p>
        {/if}
        {#key effects.profile}
          <div class="grid items-start gap-4 lg:grid-cols-2">
            <RgbEffectControls
              zone="keys"
              current={effects.keys}
              supportsRainbow={he36RainbowEffects}
              supportsFx={he36RgbFx}
              apply={(effect) => query.setEffect(profile, "keys", effect)}
            />
            <RgbEffectControls
              zone="bar"
              current={effects.bar}
              supportsHalfSpeed={he36LightbarHalfSpeed}
              apply={(effect) => query.setEffect(profile, "bar", effect)}
            />
          </div>
          {#if !keysCustomActive || !barCustomActive}
            <div class="flex flex-wrap gap-2">
              {#if !keysCustomActive}
                <Button
                  variant="outline"
                  size="sm"
                  aria-expanded={editKeys}
                  onclick={() => (editKeys = !editKeys)}
                >
                  {editKeys ? "Hide saved key colors" : "Edit saved key colors"}
                </Button>
              {/if}
              {#if !barCustomActive}
                <Button
                  variant="outline"
                  size="sm"
                  aria-expanded={editBar}
                  onclick={() => (editBar = !editBar)}
                >
                  {editBar
                    ? "Hide saved lightbar colors"
                    : "Edit saved lightbar colors"}
                </Button>
              {/if}
            </div>
          {/if}
        {/key}
      {/if}
    {/if}

    {#if showKeys || showBar}
      {#if readError}
        <div class="flex items-center gap-3">
          <p class="text-sm text-destructive" role="alert">
            Could not read LED colors. {String(readError)}
          </p>
          <Button
            variant="outline"
            size="sm"
            onclick={() => query.palette.refetch()}
          >
            Retry
          </Button>
        </div>
      {:else if loading || !palette || palette.profile !== profile || palette.layer !== query.layer}
        <p
          class="workspace-panel p-4 text-sm text-muted-foreground"
          role="status"
        >
          Reading the active profile’s LED colors…
        </p>
      {:else}
        {#if showKeys}
          <section class="workspace-panel grid gap-3 p-4 sm:p-5">
            <div class="flex flex-wrap items-center justify-between gap-2">
              <div class="flex items-center gap-3">
                <span class="workspace-icon"
                  ><KeyboardIcon class="size-5" aria-hidden="true" /></span
                >
                <h3 class="font-semibold">
                  {he36RgbEffects && query.layer === 0 && !keysCustomActive
                    ? "Saved per-key colors"
                    : "Per-key colors"}
                </h3>
              </div>
              <span
                class="font-mono text-xs text-muted-foreground"
                aria-live="polite"
              >
                {selectedKeys.size} of {numKeys} selected
              </span>
            </div>
            {#if he36LayerRgb && query.layer > 0}
              <p class="text-sm text-muted-foreground">
                Holding Fn on Layer {query.layer} shows its custom colors.
                {he36RgbEffects ? "Keys and lightbar segments" : "Keys"} without an
                override use their Layer 0 custom colors.
              </p>
            {:else}
              <p class="text-sm text-muted-foreground">
                {keysCustomActive
                  ? "Select keys to paint. Click individual keys or drag across the layout."
                  : "These colors appear when you switch the keyboard preset to Custom colors."}
              </p>
            {/if}
            <div class="flex flex-wrap items-center gap-2">
              <ColorPicker
                label="Color to apply to selected keys"
                bind:value={keyPaint}
                disabled={applying}
              />
              <Button
                size="sm"
                disabled={selectedKeys.size === 0 || applying || !paletteReady}
                onclick={() => applyColor("keys")}
              >
                {selectedKeys.size === 1
                  ? "Apply to 1 key"
                  : `Apply to ${selectedKeys.size || "selected"} keys`}
              </Button>
              <Button
                variant="ghost"
                size="sm"
                disabled={selectedKeys.size === 0 || applying}
                onclick={() => selectedKeys.clear()}
              >
                Clear selection
              </Button>
              {#if he36Reference}
                <span class="text-xs text-muted-foreground">
                  Illustrative layout · sensor indexed
                </span>
              {/if}
            </div>

            <AreaSelect
              selections={selectedKeys}
              class={[
                "rounded-xl border bg-muted/40 p-2 sm:p-3",
                applying && "pointer-events-none",
              ]}
            >
              {#if he36Reference}
                <KeyboardEditorKeyboard
                  class="h-[clamp(12rem,34vw,23rem)] flex-none p-1"
                >
                  {#snippet keyGenerator(key)}
                    {@const color = keyColor(key)}
                    {@const code = keymap?.[query.layer]?.[key]}
                    <Toggle.Root
                      bind:pressed={
                        () => selectedKeys.has(key),
                        (pressed) => {
                          if (pressed) selectedKeys.add(key)
                          else selectedKeys.delete(key)
                        }
                      }
                      aria-label="Select key {keycodeLabel(
                        code,
                      )}, LED index {key}"
                      data-selectable
                      data-selectable-index={key}
                      onmousedown={(event) => event.stopPropagation()}
                      class="size-full rounded-md"
                      disabled={applying}
                    >
                      {#snippet child({ props })}
                        {#if code === undefined}
                          <button
                            type="button"
                            style="background-color: {color}; color: {foreground(
                              color,
                            )}"
                            class="flex size-full flex-col items-center justify-center rounded-md border p-1 text-[0.65em] text-card-foreground ring-offset-background outline-none focus-visible:ring-2 focus-visible:ring-ring data-[state=on]:ring-2 data-[state=on]:ring-primary"
                            {...props}
                          >
                            <span>Key {key + 1}</span>
                          </button>
                        {:else}
                          <KeycodeButton.Root
                            keycode={code}
                            style="background-color: {color}; color: {foreground(
                              color,
                            )}"
                            class="border-card-foreground/20 p-1 text-card-foreground ring-offset-background outline-none focus-visible:ring-2 focus-visible:ring-ring data-[state=on]:ring-2 data-[state=on]:ring-primary"
                            {...props}
                          />
                        {/if}
                      {/snippet}
                    </Toggle.Root>
                  {/snippet}
                </KeyboardEditorKeyboard>
              {:else}
                <div
                  class="grid grid-cols-2 gap-2 sm:grid-cols-4 lg:grid-cols-6"
                >
                  {#each Array.from({ length: numKeys }, (_, index) => index) as index (index)}
                    {@const code = keymap?.[query.layer]?.[index]}
                    <Toggle.Root
                      bind:pressed={
                        () => selectedKeys.has(index),
                        (pressed) => {
                          if (pressed) selectedKeys.add(index)
                          else selectedKeys.delete(index)
                        }
                      }
                      aria-label="Select key {keycodeLabel(
                        code,
                      )}, LED index {index}"
                      data-selectable
                      data-selectable-index={index}
                      onmousedown={(event) => event.stopPropagation()}
                      disabled={applying}
                    >
                      {#snippet child({ props })}
                        <button
                          type="button"
                          style="background-color: {keyColor(
                            index,
                          )}; color: {foreground(keyColor(index))}"
                          class="flex w-full items-center justify-between gap-2 rounded-md border p-3 text-sm text-card-foreground ring-offset-background outline-none focus-visible:ring-2 focus-visible:ring-ring data-[state=on]:ring-2 data-[state=on]:ring-primary"
                          {...props}
                        >
                          <span
                            >{code === undefined
                              ? `Key ${index + 1}`
                              : keycodeLabel(code)}</span
                          >
                        </button>
                      {/snippet}
                    </Toggle.Root>
                  {/each}
                </div>
              {/if}
            </AreaSelect>
          </section>
        {/if}

        {#if showBar}
          <section class="workspace-panel grid gap-3 p-4 sm:p-5">
            <div class="flex flex-wrap items-center justify-between gap-2">
              <div class="flex items-center gap-3">
                <span class="workspace-icon"
                  ><PaletteIcon class="size-5" aria-hidden="true" /></span
                >
                <h3 class="font-semibold">
                  {he36RgbEffects && query.layer === 0 && !barCustomActive
                    ? "Saved lightbar colors"
                    : "Lightbar colors"}
                </h3>
              </div>
              <span
                class="font-mono text-xs text-muted-foreground"
                aria-live="polite"
              >
                {selectedBar.size} of {HE36_LED_BAR_COUNT} selected
              </span>
            </div>
            <p class="text-sm text-muted-foreground">
              {he36RgbEffects && query.layer === 0 && !barCustomActive
                ? "The lightbar uses this palette when its preset is Custom colors."
                : "Select one or more segments to apply the same color."}
            </p>
            <div class="flex flex-wrap items-center gap-2">
              <ColorPicker
                label="Color to apply to selected lightbar LEDs"
                bind:value={barPaint}
                disabled={applying}
              />
              <Button
                size="sm"
                disabled={selectedBar.size === 0 || applying || !paletteReady}
                onclick={() => applyColor("bar")}
              >
                {selectedBar.size === 1
                  ? "Apply to 1 LED"
                  : `Apply to ${selectedBar.size || "selected"} LEDs`}
              </Button>
              <Button
                variant="ghost"
                size="sm"
                disabled={selectedBar.size === 0 || applying}
                onclick={() => selectedBar.clear()}
              >
                Clear selection
              </Button>
            </div>
            <AreaSelect
              selections={selectedBar}
              class={[
                "grid grid-cols-5 gap-1 rounded-full border bg-zinc-950 p-2 shadow-inner",
                applying && "pointer-events-none",
              ]}
            >
              {#each Array.from({ length: HE36_LED_BAR_COUNT }, (_, index) => index) as index (index)}
                <Toggle.Root
                  bind:pressed={
                    () => selectedBar.has(index),
                    (pressed) => {
                      if (pressed) selectedBar.add(index)
                      else selectedBar.delete(index)
                    }
                  }
                  aria-label="Select light bar LED {index + 1}"
                  data-selectable
                  data-selectable-index={index}
                  onmousedown={(event) => event.stopPropagation()}
                  disabled={applying}
                >
                  {#snippet child({ props })}
                    <button
                      type="button"
                      style="background-color: {barColor(
                        index,
                      )}; color: {foreground(barColor(index))}"
                      class="flex min-h-11 items-center justify-center rounded-sm border border-white/15 text-xs font-medium shadow-inner outline-none first:rounded-l-full last:rounded-r-full focus-visible:ring-2 focus-visible:ring-white data-[state=on]:ring-2 data-[state=on]:ring-white data-[state=on]:ring-inset"
                      {...props}
                    >
                      {index + 1}
                    </button>
                  {/snippet}
                </Toggle.Root>
              {/each}
            </AreaSelect>
          </section>
        {/if}
      {/if}
    {/if}

    {#if (keyboard.metadata.he36LightingPolicy && keyboard.he36LightingPolicy) || he36RgbBrightnessExperiment}
      <details class="workspace-panel group">
        <summary
          class="flex min-h-14 cursor-pointer list-none items-center gap-3 rounded-xl px-4 py-3 focus-visible:ring-2 focus-visible:ring-ring sm:px-5 [&::-webkit-details-marker]:hidden"
        >
          <SlidersHorizontalIcon
            class="size-5 shrink-0 text-muted-foreground"
            aria-hidden="true"
          />
          <span class="grow">
            <span class="block text-sm font-semibold">Lighting settings</span>
            <span class="block text-sm text-muted-foreground">
              {keyboard.metadata.he36LightingPolicy &&
              keyboard.he36LightingPolicy
                ? "Caps Lock and inactivity"
                : ""}
              {keyboard.metadata.he36LightingPolicy &&
              keyboard.he36LightingPolicy &&
              he36RgbBrightnessExperiment
                ? " · "
                : ""}
              {he36RgbBrightnessExperiment ? "Brightness limits" : ""}
            </span>
          </span>
          <ChevronDownIcon
            class="size-4 shrink-0 text-muted-foreground group-open:rotate-180"
            aria-hidden="true"
          />
        </summary>
        <div
          class="grid grid-cols-[repeat(auto-fit,minmax(min(100%,19rem),1fr))] items-start gap-3 border-t p-4 sm:p-5"
        >
          {#if keyboard.metadata.he36LightingPolicy && keyboard.he36LightingPolicy && tab === "lighting"}
            <LightingPolicy />
          {/if}

          {#if he36RgbBrightnessExperiment}
            <section class="workspace-panel grid content-start gap-3 p-4">
              <h3 class="text-base font-semibold">Brightness limits</h3>
              <p class="text-sm text-muted-foreground">
                {#if he36RgbBrightnessPersistent}
                  Use Save to keyboard to keep these limits after power-off.
                {:else}
                  These limits reset to 32 when the keyboard restarts.
                {/if}
                The 256 setting uses the maximum 8-bit output of 255. Dense scenes
                are limited to the original duty budget.
              </p>
              {#if brightnessCaps}
                <div class="grid gap-3 sm:grid-cols-2">
                  {#each lightingZones as zone (zone)}
                    <label class="grid gap-1 text-sm">
                      {zone === "keys"
                        ? "Keyboard maximum"
                        : "Lightbar maximum"}
                      <select
                        class="min-h-10 rounded-md border border-input bg-background px-3"
                        value={brightnessCaps[zone]}
                        disabled={brightnessBusy}
                        onchange={(event) => {
                          const cap = Number(
                            event.currentTarget.value,
                          ) as HE36LedCap
                          event.currentTarget.value = String(
                            brightnessCaps?.[zone] ?? 32,
                          )
                          void setBrightnessCap(zone, cap)
                        }}
                      >
                        {#each he36LedCaps as cap (cap)}
                          <option value={cap}>{cap}</option>
                        {/each}
                      </select>
                    </label>
                  {/each}
                </div>
              {:else if brightnessBusy}
                <p class="text-sm text-muted-foreground" role="status">
                  Reading brightness limits…
                </p>
              {:else}
                <Button
                  class="w-fit"
                  variant="outline"
                  size="sm"
                  onclick={loadBrightnessCaps}
                >
                  Read brightness limits
                </Button>
              {/if}
              {#if brightnessError}
                <p class="text-sm text-destructive" role="alert">
                  {brightnessError}
                </p>
              {/if}
            </section>
          {/if}
        </div>
      </details>
    {/if}
  </div>
</FixedScrollArea>
