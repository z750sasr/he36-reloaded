<script lang="ts">
  import { Button } from "$lib/components/ui/button"
  import { keyboardContext } from "$lib/keyboard"
  import { getKeycodeMetadata } from "$lib/keycodes"
  import { toast } from "svelte-sonner"
  import { keymapQueryContext } from "../queries/keymap-query.svelte"

  const keyboard = keyboardContext.get()
  const keymapQuery = keymapQueryContext.get()
  const max = (1 << keyboard.metadata.adcResolution) - 1
  let selected = $state(0)
  let span = $state<number | undefined>(0)
  let loadedKey = $state(-1)
  let applying = $state(false)
  let error = $state("")

  $effect(() => {
    const key = selected
    let active = true
    void keyboard.calibrationThreshold?.(key).then(
      (value) => {
        if (!active) return
        span = value
        loadedKey = key
        error = ""
      },
      (reason) => {
        if (active) error = String(reason)
      },
    )
    return () => {
      active = false
    }
  })

  async function apply() {
    if (loadedKey !== selected || span === undefined) return
    applying = true
    error = ""
    try {
      span = await keyboard.calibrationThreshold?.(selected, span)
      toast.success(
        "Threshold applied. Save to keyboard to keep it after restart.",
      )
    } catch (reason) {
      error = String(reason)
    } finally {
      applying = false
    }
  }
</script>

<section class="flex flex-col gap-2 rounded-md border p-3">
  <h3 class="text-sm font-medium">Per-key bottom-out threshold</h3>
  <p class="text-sm text-muted-foreground">
    Set the ADC difference from rest to bottom-out for each switch. Use 0 for
    automatic calibration.
  </p>
  <label class="flex flex-col gap-1 text-sm">
    Key
    <select
      class="rounded-md border bg-background p-2"
      bind:value={selected}
      disabled={applying}
      onchange={() => {
        loadedKey = -1
        error = ""
      }}
    >
      {#each Array.from({ length: keyboard.metadata.numKeys }, (_, key) => key) as key (key)}
        {@const binding = keymapQuery.keymap.current?.[0]?.[key]}
        <option value={key}
          >{binding === undefined
            ? "Key"
            : getKeycodeMetadata(binding, keyboard.metadata).name} ({key +
            1})</option
        >
      {/each}
    </select>
  </label>
  <label class="flex flex-col gap-1 text-sm">
    ADC counts
    <input
      class="rounded-md border bg-background p-2"
      type="number"
      min={0}
      {max}
      bind:value={span}
      disabled={applying || loadedKey !== selected}
    />
  </label>
  <Button
    size="sm"
    onclick={apply}
    disabled={applying ||
      loadedKey !== selected ||
      span === undefined ||
      !Number.isInteger(span) ||
      span < 0 ||
      span > max}
  >
    Apply threshold
  </Button>
  {#if error}<p role="alert" class="text-sm text-destructive">{error}</p>{/if}
</section>
