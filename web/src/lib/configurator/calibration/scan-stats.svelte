<script lang="ts">
  import { keyboardContext } from "$lib/keyboard"

  const { active }: { active: boolean } = $props()
  const keyboard = keyboardContext.get()
  const { he36ScanStats, he36ProfileNames } = keyboard.metadata
  let scanStats = $state<Awaited<
    ReturnType<NonNullable<typeof keyboard.getScanStats>>
  > | null>(null)

  $effect(() => {
    if (!active || !he36ScanStats || !keyboard.getScanStats) return
    let stopped = false
    let pending = false
    async function refresh() {
      if (pending) return
      pending = true
      try {
        const stats = await keyboard.getScanStats?.()
        if (!stopped && stats) scanStats = stats
      } catch {
        if (!stopped) scanStats = null
      } finally {
        pending = false
      }
    }
    void refresh()
    const interval = setInterval(refresh, 2000)
    return () => {
      stopped = true
      clearInterval(interval)
    }
  })
</script>

{#if he36ScanStats}
  <dl
    class="flex flex-wrap gap-x-5 gap-y-2 rounded-lg border bg-card px-3 py-2 text-sm"
  >
    <div>
      <dt class="text-muted-foreground">Full 36-key scan rate</dt>
      <dd class="font-mono font-semibold tabular-nums">
        {scanStats?.hz ? scanStats.hz.toLocaleString() + " Hz" : "—"}
      </dd>
    </div>
    {#if scanStats}
      <div>
        <dt class="text-muted-foreground">ADC stalls since boot</dt>
        <dd class="font-mono font-semibold tabular-nums">
          {scanStats.errors.toLocaleString()}
        </dd>
      </div>
      {#if he36ProfileNames}
        <div>
          <dt class="text-muted-foreground">Active key configuration</dt>
          <dd class="font-semibold">
            {scanStats.slowProfile ? "Slow flash" : "RAM"}
          </dd>
        </div>
      {/if}
    {/if}
  </dl>
{/if}
