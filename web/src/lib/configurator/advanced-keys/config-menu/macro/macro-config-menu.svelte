<!--
This program is free software: you can redistribute it and/or modify it under
the terms of the GNU General Public License as published by the Free Software
Foundation, either version 3 of the License, or (at your option) any later
version.

This program is distributed in the hope that it will be useful, but WITHOUT
ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
FOR A PARTICULAR PURPOSE. See the GNU General Public License for more
details.

You should have received a copy of the GNU General Public License along with
this program. If not, see <https://www.gnu.org/licenses/>.
-->

<script lang="ts">
  import GripVerticalIcon from "@lucide/svelte/icons/grip-vertical"
  import PlusIcon from "@lucide/svelte/icons/plus"
  import FixedScrollArea from "$lib/components/fixed-scroll-area.svelte"
  import { Button } from "$lib/components/ui/button"
  import * as Dialog from "$lib/components/ui/dialog"
  import * as Empty from "$lib/components/ui/empty"
  import * as Tabs from "$lib/components/ui/tabs"
  import { globalStateContext } from "$lib/configurator/context.svelte"
  import {
    findEmptyMacroNodes,
    getMacroSequence,
  } from "$lib/configurator/lib/advanced-keys"
  import { textToMacro } from "$lib/configurator/lib/quick-macro"
  import { macrosQueryContext } from "$lib/configurator/queries/macros-query.svelte"
  import type { HMK_AKMacro } from "$lib/libhmk/advanced-keys"
  import { Keycode } from "$lib/libhmk/keycodes"
  import {
    HMK_MACRO_NODE_NONE,
    HMK_MacroAction,
    HMK_MAX_MACRO_DELAY,
    type HMK_MacroNode,
  } from "$lib/libhmk/macro"
  import { numberNullable, stringNullable } from "$lib/utils"
  import { ToggleGroup } from "bits-ui"
  import { configMenuStateContext } from "../context.svelte"
  import KeyTesterTab from "../key-tester-tab.svelte"
  import TickRateSlider from "../tick-rate-slider.svelte"
  import {
    MacroConfigMenuState,
    macroConfigMenuStateContext,
  } from "./context.svelte"
  import MacroBindingsTab from "./macro-bindings-tab.svelte"
  import MacroNode from "./macro-node.svelte"

  const macroConfigMenuState = macroConfigMenuStateContext.set(
    new MacroConfigMenuState(),
  )

  const configMenuState = configMenuStateContext.get()
  const action = $derived(configMenuState.advancedKey.action as HMK_AKMacro)
  const { advancedKeys, macros } = $derived(configMenuState)
  const { macroNodeId } = $derived(macroConfigMenuState)
  const macrosQuery = macrosQueryContext.get()

  const macroSequence = $derived(getMacroSequence(macros, action.head))
  const emptyMacroNodes = $derived(findEmptyMacroNodes(macros, advancedKeys))
  const globalState = globalStateContext.get()
  let quickOpen = $state(false)
  let quickText = $state("")
  let quickDelay = $state<number | undefined>(30)
  let error = $state("")
  let busy = $state(false)
  let dragged = $state<number | null>(null)
  let dropIndex = $state<number | null>(null)

  // The device accepts contiguous writes. Keep nodes outside the edited range.
  function writeNodes(edits: [number, HMK_MacroNode][]) {
    const ids = edits.map(([id]) => id)
    const offset = Math.min(...ids)
    const end = Math.max(...ids)
    const data = macros.slice(offset, end + 1)
    for (const [id, node] of edits) data[id - offset] = node
    return macrosQuery.set({ offset, data }, true)
  }

  async function insert(input: HMK_MacroNode[] | string) {
    const insertAfter =
      macroNodeId === null ? -1 : macroSequence.indexOf(macroNodeId)
    const prefix =
      insertAfter >= 0 ? macroSequence.slice(0, insertAfter + 1) : macroSequence
    const nodes =
      typeof input === "string"
        ? textToMacro(
            input,
            quickDelay ?? NaN,
            prefix.map((id) => macros[id]),
          )
        : input
    if (!nodes.length) throw new Error("Enter some text.")
    if (nodes.length > emptyMacroNodes.length) {
      throw new Error(
        `This needs ${nodes.length} actions. Only ${emptyMacroNodes.length} slots are free.`,
      )
    }
    const profile = globalState.profile
    const predecessor = prefix.at(-1)
    const successor =
      predecessor === undefined ? HMK_MACRO_NODE_NONE : macros[predecessor].next
    const ids = emptyMacroNodes.slice(0, nodes.length)
    const edits = ids.map<[number, HMK_MacroNode]>((id, i) => [
      id,
      { ...nodes[i], next: ids[i + 1] ?? successor },
    ])
    await writeNodes(edits)
    if (globalState.profile !== profile)
      throw new Error(
        "The active profile changed during insertion. Try again in the intended profile.",
      )
    if (predecessor === undefined) {
      await configMenuState.updateAction({ ...action, head: ids[0] }, true)
    } else {
      await macrosQuery.set(
        {
          offset: predecessor,
          data: [{ ...macros[predecessor], next: ids[0] }],
        },
        true,
      )
    }
    macroConfigMenuState.macroNodeId = ids[0]
  }

  async function edit(operation: () => Promise<void>) {
    if (busy) return
    busy = true
    error = ""
    try {
      await operation()
    } catch (reason) {
      error = reason instanceof Error ? reason.message : String(reason)
    } finally {
      busy = false
    }
  }

  async function move(from: number, to: number) {
    if (from === to || to < 0 || to >= macroSequence.length) return
    await edit(async () => {
      const order = [...macroSequence]
      const [moved] = order.splice(from, 1)
      order.splice(to, 0, moved)
      const selection = macroNodeId === null ? -1 : order.indexOf(macroNodeId)
      const edits: [number, HMK_MacroNode][] = []
      for (let i = Math.min(from, to); i <= Math.max(from, to); i++) {
        const slot = macroSequence[i]
        edits.push([slot, { ...macros[order[i]], next: macros[slot].next }])
      }
      await writeNodes(edits)
      if (selection >= 0)
        macroConfigMenuState.macroNodeId = macroSequence[selection]
    })
  }

  function dropPosition(event: DragEvent, index: number) {
    const row = (event.currentTarget as HTMLDivElement).getBoundingClientRect()
    return index + Number(event.clientY >= (row.top + row.bottom) / 2)
  }
</script>

<FixedScrollArea class="flex flex-col gap-4 p-4 pt-0">
  <div class="grid text-sm">
    <span class="font-medium">Configure Macro Actions</span>
    <span class="text-muted-foreground">
      Create a sequence of actions to be triggered when the key is pressed.
      Assign bindings for each action using the menu on the right.
    </span>
  </div>
  <div class="flex flex-col gap-4">
    <div class="flex justify-end gap-2">
      <Button
        size="sm"
        variant="outline"
        disabled={busy || !emptyMacroNodes.length}
        onclick={() => {
          error = ""
          quickOpen = true
        }}>Quick Macro</Button
      >
      <Button
        disabled={busy || !emptyMacroNodes.length}
        onclick={() =>
          edit(() =>
            insert([
              {
                keycode: Keycode.KC_NO,
                action: HMK_MacroAction.TAP,
                delay: 0,
                next: HMK_MACRO_NODE_NONE,
              },
            ]),
          )}
        size="sm"
        variant="outline"
      >
        <PlusIcon /> Add
      </Button>
    </div>
    {#if error && !quickOpen}<p class="text-sm text-destructive" role="alert">
        {error}
      </p>{/if}
    {#if macroSequence.length === 0}
      <Empty.Root class="border border-dashed">
        <Empty.Header>
          <Empty.Description>No macro actions...</Empty.Description>
        </Empty.Header>
      </Empty.Root>
    {:else}
      <ToggleGroup.Root
        bind:value={
          () => stringNullable(macroNodeId),
          (v) => (macroConfigMenuState.macroNodeId = numberNullable(v))
        }
        class="grid grid-flow-row gap-2"
        type="single"
      >
        {#each macroSequence as macroNodeId, i (macroNodeId)}
          <div
            role="group"
            aria-label="Macro action {i + 1}"
            class="relative flex items-center gap-1"
            inert={busy}
            ondragover={(event) => {
              if (dragged === null) return
              event.preventDefault()
              dropIndex = dropPosition(event, i)
            }}
            ondrop={(event) => {
              if (dragged === null) return
              event.preventDefault()
              const from = dragged
              const position = dropPosition(event, i)
              dragged = dropIndex = null
              void move(from, position - Number(from < position))
            }}
          >
            {#if dragged !== null && (dropIndex === i || (dropIndex === macroSequence.length && i === macroSequence.length - 1))}
              <div
                aria-hidden="true"
                class="pointer-events-none absolute inset-x-0 z-10 h-0.5 bg-primary"
                class:-top-1={dropIndex === i}
                class:-bottom-1={dropIndex !== i}
              ></div>
            {/if}
            <button
              type="button"
              draggable="true"
              class="cursor-grab rounded p-1 text-muted-foreground hover:bg-muted active:cursor-grabbing"
              aria-label="Reorder action {i + 1}"
              title="Drag or use Alt + ↑ / ↓"
              ondragstart={(event) => {
                event.dataTransfer?.setData("text/plain", String(i))
                dragged = i
              }}
              ondragend={() => {
                dragged = dropIndex = null
              }}
              onkeydown={(event) => {
                if (
                  !event.altKey ||
                  !["ArrowUp", "ArrowDown"].includes(event.key)
                )
                  return
                event.preventDefault()
                void move(i, i + (event.key === "ArrowUp" ? -1 : 1))
              }}
            >
              <GripVerticalIcon class="size-4" />
            </button>
            <MacroNode
              {macroNodeId}
              prevNodeId={i === 0 ? null : macroSequence[i - 1]}
            />
          </div>
        {/each}
      </ToggleGroup.Root>
    {/if}
  </div>
</FixedScrollArea>
<Dialog.Root bind:open={quickOpen}>
  <Dialog.Content>
    <Dialog.Header>
      <Dialog.Title>Quick Macro</Dialog.Title>
      <Dialog.Description
        >Use a US keyboard layout with Caps Lock off. Press once to play the
        full macro. On older firmware, hold the key until playback finishes.</Dialog.Description
      >
    </Dialog.Header>
    <form
      class="grid gap-4"
      onsubmit={(event) => {
        event.preventDefault()
        void edit(async () => {
          await insert(quickText)
          quickText = ""
          quickOpen = false
        })
      }}
    >
      <label class="grid gap-1.5 text-sm font-medium">
        Text
        <textarea
          class="min-h-28 rounded-md border bg-background p-2"
          bind:value={quickText}
          required
          disabled={busy}
        ></textarea>
      </label>
      <label class="grid gap-1.5 text-sm font-medium">
        Delay between characters (ms)
        <input
          class="h-9 rounded-md border bg-background px-2"
          type="number"
          min="0"
          max={HMK_MAX_MACRO_DELAY}
          bind:value={quickDelay}
          required
          disabled={busy}
        />
      </label>
      {#if error}<p class="text-sm text-destructive" role="alert">
          {error}
        </p>{/if}
      <Dialog.Footer
        ><Button type="submit" disabled={busy}>Insert actions</Button
        ></Dialog.Footer
      >
    </form>
  </Dialog.Content>
</Dialog.Root>
<FixedScrollArea class="flex flex-col gap-4 p-4 pt-0">
  <Tabs.Root value="bindings">
    <Tabs.List>
      <Tabs.Trigger value="bindings">Bindings</Tabs.Trigger>
      <Tabs.Trigger value="advanced">Advanced</Tabs.Trigger>
      <Tabs.Trigger value="key-tester">Key Tester</Tabs.Trigger>
    </Tabs.List>
    <div class="p-2">
      <Tabs.Content value="bindings">
        {#snippet child({ props })}
          <MacroBindingsTab {...props} />
        {/snippet}
      </Tabs.Content>
      <Tabs.Content value="advanced">
        {#snippet child({ props })}
          <TickRateSlider {...props} />
        {/snippet}
      </Tabs.Content>
      <Tabs.Content value="key-tester">
        {#snippet child({ props })}
          <KeyTesterTab {...props} />
        {/snippet}
      </Tabs.Content>
    </div>
  </Tabs.Root>
</FixedScrollArea>
