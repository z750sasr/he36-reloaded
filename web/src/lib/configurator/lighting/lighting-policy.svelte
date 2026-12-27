<script lang="ts">
  import { Button } from "$lib/components/ui/button"
  import { keyboardContext } from "$lib/keyboard"
  import {
    he36ColorHex,
    he36DeviceColor,
    type HE36LightingPolicy,
  } from "$lib/libhmk/commands/he36-led"
  import { onMount } from "svelte"
  import ColorPicker from "./color-picker.svelte"

  const keyboard = keyboardContext.get()
  let policy = $state<HE36LightingPolicy>()
  let capsIndicator = $state(false)
  let bedsideLamp = $state(false)
  let capsColor = $state("#ffffff")
  const deviceColor = $derived(he36DeviceColor(capsColor))
  let timeoutSeconds = $state<number>()
  let blankBoth = $state(false)
  let busy = $state(false)
  let error = $state("")
  const valid = $derived(
    timeoutSeconds !== undefined &&
      Number.isInteger(timeoutSeconds) &&
      timeoutSeconds >= 0 &&
      timeoutSeconds <= 86400,
  )
  const edited = $derived(
    policy &&
      (policy.capsIndicator !== capsIndicator ||
        (policy.bedsideLamp !== undefined &&
          policy.bedsideLamp !== bedsideLamp) ||
        policy.capsColor?.some(
          (value, index) => deviceColor[index] !== value,
        ) ||
        policy.timeoutSeconds !== timeoutSeconds ||
        policy.blankBoth !== blankBoth),
  )

  async function update(apply: boolean) {
    if (!keyboard.he36LightingPolicy || busy) return
    if (apply && (!valid || timeoutSeconds === undefined)) return
    busy = true
    error = ""
    try {
      const next = await keyboard.he36LightingPolicy(
        apply && timeoutSeconds !== undefined
          ? {
              capsIndicator,
              bedsideLamp:
                policy?.bedsideLamp === undefined ? undefined : bedsideLamp,
              capsColor: policy?.capsColor ? deviceColor : undefined,
              timeoutSeconds,
              blankBoth,
            }
          : undefined,
      )
      if (apply || !edited) {
        capsIndicator = next.capsIndicator
        bedsideLamp = next.bedsideLamp ?? false
        capsColor = next.capsColor ? he36ColorHex(next.capsColor) : "#ffffff"
        timeoutSeconds = next.timeoutSeconds
        blankBoth = next.blankBoth
      }
      policy = next
    } catch (cause) {
      error = cause instanceof Error ? cause.message : String(cause)
    } finally {
      busy = false
    }
  }

  onMount(() => {
    void update(false)
  })
</script>

<section class="workspace-panel grid gap-3 p-4">
  <h3 class="text-base font-semibold">Lighting behavior</h3>
  {#if policy}
    {#if policy.bedsideLamp !== undefined}
      <div class="grid gap-1">
        <label class="flex items-center gap-2 text-sm font-medium">
          <input
            type="checkbox"
            bind:checked={bedsideLamp}
            disabled={busy}
            aria-describedby="lamp-hint"
          />
          Bedside lamp
        </label>
        <p id="lamp-hint" class="text-sm text-muted-foreground">
          Keep both lighting effects running on 5 V power when the PC sleeps or
          shuts down. Use a port or charger that can power the LEDs in standby.
          The inactivity timeout below still applies.
        </p>
      </div>
    {/if}
    <label class="flex items-center gap-2 text-sm">
      <input type="checkbox" bind:checked={capsIndicator} disabled={busy} />
      Caps Lock indicator
    </label>
    {#if policy.capsColor}
      <div class="flex flex-wrap items-center gap-2 text-sm">
        <span>Caps Lock color</span>
        <ColorPicker
          bind:value={capsColor}
          label="Caps Lock color"
          disabled={busy || !capsIndicator}
        />
      </div>
    {/if}
    <div class="flex flex-wrap gap-3">
      <label class="grid gap-1 text-sm">
        LED inactivity timeout (seconds)
        <input
          class="w-full rounded-md border border-input bg-background p-2"
          type="number"
          min="0"
          max="86400"
          step="1"
          bind:value={timeoutSeconds}
          disabled={busy}
          aria-describedby="lighting-timeout-hint"
        />
      </label>
      <label class="grid gap-1 text-sm">
        After timeout
        <select
          class="rounded-md border border-input bg-background p-2"
          bind:value={blankBoth}
          disabled={busy || timeoutSeconds === 0}
        >
          <option value={false}>Turn off keyboard LEDs only</option>
          <option value={true}>Turn off keyboard LEDs and lightbar</option>
        </select>
      </label>
    </div>
    <p id="lighting-timeout-hint" class="text-sm text-muted-foreground">
      0 disables the inactivity timeout.
      {#if bedsideLamp && timeoutSeconds && !blankBoth}
        The lightbar will stay on after the keyboard LEDs turn off.
      {/if}
    </p>
    <p class="text-sm text-muted-foreground">
      Host Caps Lock {policy.hostCaps === null
        ? "unknown"
        : policy.hostCaps
          ? "on"
          : "off"}.
      {#if policy.timedOut}Lighting has timed out.{/if}
    </p>
    <div class="flex flex-wrap items-center gap-3">
      <Button
        size="sm"
        disabled={busy || !valid || !edited}
        onclick={() => update(true)}
      >
        {busy ? "Applying…" : "Apply lighting behavior"}
      </Button>
      <Button
        size="sm"
        variant="outline"
        disabled={busy}
        onclick={() => update(false)}
      >
        Refresh status
      </Button>
      {#if keyboard.he36LightingPending}
        <span class="text-sm text-muted-foreground" role="status">
          Applied. Use Save to keyboard to keep these settings after a restart.
        </span>
      {/if}
    </div>
  {:else if busy}
    <p class="text-sm text-muted-foreground">Reading lighting settings...</p>
  {:else if error}
    <Button size="sm" variant="outline" onclick={() => update(false)}
      >Retry</Button
    >
  {/if}
  {#if error}
    <p class="text-sm text-destructive" role="alert">{error}</p>
  {/if}
</section>
