<script lang="ts">
  import CheckIcon from "@lucide/svelte/icons/check"
  import ChevronDownIcon from "@lucide/svelte/icons/chevron-down"
  import { Button, buttonVariants } from "$lib/components/ui/button"
  import * as Popover from "$lib/components/ui/popover"

  let {
    value = $bindable(),
    label,
    disabled = false,
  }: {
    value: string
    label: string
    disabled?: boolean
  } = $props()

  const swatches = [
    ["White", "#ffffff"],
    ["Red", "#ef4444"],
    ["Orange", "#f97316"],
    ["Amber", "#fbbf24"],
    ["Lime", "#84cc16"],
    ["Green", "#22c55e"],
    ["Cyan", "#22d3ee"],
    ["Blue", "#3b82f6"],
    ["Violet", "#8b5cf6"],
    ["Pink", "#ec4899"],
    ["Slate", "#64748b"],
    ["Black", "#000000"],
  ] as const
</script>

<Popover.Root>
  <Popover.Trigger
    aria-label={label}
    class={buttonVariants({
      variant: "outline",
      size: "sm",
      class: "gap-2 font-normal",
    })}
    {disabled}
  >
    <span class="size-4 rounded border shadow-xs" style:background-color={value}
    ></span>
    <span class="font-mono text-xs uppercase">{value}</span>
    <ChevronDownIcon class="size-3.5 text-muted-foreground" />
  </Popover.Trigger>
  <Popover.Content align="start" class="grid w-60 gap-3 p-3">
    <div class="grid grid-cols-6 gap-1">
      {#each swatches as [name, color] (color)}
        <Button
          type="button"
          variant="ghost"
          size="icon-sm"
          aria-label={name}
          aria-pressed={value === color}
          class="p-0"
          onclick={() => (value = color)}
        >
          <span
            class="flex size-6 items-center justify-center rounded border"
            style:background-color={color}
          >
            {#if value === color}<CheckIcon
                class="size-3 rounded bg-background/85 text-foreground"
              />{/if}
          </span>
        </Button>
      {/each}
    </div>
    <label
      class="flex cursor-pointer items-center justify-between gap-3 rounded-md border px-2.5 py-1.5 text-sm"
    >
      Custom color
      <input
        type="color"
        bind:value
        aria-label="Custom color for {label}"
        class="h-7 w-10 cursor-pointer rounded border bg-background p-1"
      />
    </label>
  </Popover.Content>
</Popover.Root>
