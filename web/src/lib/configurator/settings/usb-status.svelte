<script lang="ts">
  import { keyboardContext } from "$lib/keyboard"
  import type { HE36UsbStatus } from "$lib/libhmk/commands/he36-diagnostics"

  const { active }: { active: boolean } = $props()
  const keyboard = keyboardContext.get()
  let open = $state(false)
  let result = $state<HE36UsbStatus>()
  let throughput = $state<number>()
  let error = $state("")
  const format = new Intl.NumberFormat(undefined, { maximumFractionDigits: 1 })

  $effect(() => {
    if (!active || !open || !keyboard.he36UsbStatus) return
    let live = true
    let busy = false
    let previous: { completed: number; at: number } | undefined
    const refresh = async () => {
      if (busy) return
      busy = true
      try {
        const next = await keyboard.he36UsbStatus?.()
        if (!live || !next) return
        const at = performance.now()
        throughput =
          previous && at > previous.at
            ? (((next.completed - previous.completed) >>> 0) * 1000) /
              (at - previous.at)
            : undefined
        previous = { completed: next.completed, at }
        result = next
        error = ""
      } catch (reason) {
        if (live) error = String(reason)
      } finally {
        busy = false
      }
    }
    void refresh()
    const interval = setInterval(refresh, 500)
    return () => {
      live = false
      clearInterval(interval)
    }
  })
</script>

<details
  class="rounded-lg border p-4"
  ontoggle={(event) => (open = event.currentTarget.open)}
>
  <summary class="cursor-pointer text-sm font-semibold"
    >USB transport diagnostics</summary
  >
  {#if error}
    <p class="mt-2 text-sm text-destructive" role="alert">{error}</p>
  {:else if result}
    <dl
      class="mt-2 grid grid-cols-[1fr_auto] gap-x-4 gap-y-1 text-sm tabular-nums"
    >
      <dt>Measured successful reports per second</dt>
      <dd class="text-right">
        {throughput === undefined ? "?" : format.format(throughput)}
      </dd>
      {#each result.readings as [label, value] (label)}
        <dt>{label}</dt>
        <dd class="text-right">
          {typeof value === "number" ? format.format(value) : value}
        </dd>
      {/each}
    </dl>
  {:else if open}
    <p class="mt-2 text-sm text-muted-foreground">Reading USB status?</p>
  {/if}
</details>
