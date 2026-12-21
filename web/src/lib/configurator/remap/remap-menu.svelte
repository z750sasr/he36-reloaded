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
  import CommitSlider from "$lib/components/commit-slider.svelte"
  import FixedScrollArea from "$lib/components/fixed-scroll-area.svelte"
  import KeycodeAccordion from "$lib/components/keycode-accordion.svelte"
  import { keyboardContext } from "$lib/keyboard"
  import { resource } from "runed"
  import { toast } from "svelte-sonner"
  import {
    displayLayoutContext,
    globalStateContext,
    remapStateContext,
  } from "../context.svelte"
  import { keymapQueryContext } from "../queries/keymap-query.svelte"

  const allKeys = $derived(
    displayLayoutContext.get().displayKeys.map(({ key }) => key),
  )

  const remapState = remapStateContext.get()
  const { layer, key } = $derived(remapState)

  const keymapQuery = keymapQueryContext.get()
  const keyboard = keyboardContext.get()
  const { profile } = $derived(globalStateContext.get())
  let changingSpeed = $state(false)
  const mouseSpeed = resource(
    () => profile,
    async (profile, _, { signal }) => {
      if (!keyboard.metadata.he36MouseMotion) return
      const speed = await keyboard.getMouseSpeed?.(profile)
      signal.throwIfAborted()
      return { profile, speed }
    },
  )

  async function setMouseSpeed(speed: number) {
    changingSpeed = true
    try {
      await keyboard.setMouseSpeed?.(profile, speed)
    } catch (error) {
      toast.error(String(error))
    } finally {
      await mouseSpeed.refetch()
      changingSpeed = false
    }
  }
</script>

<FixedScrollArea class="p-4">
  {#if keyboard.metadata.he36MouseMotion}
    {#if mouseSpeed.error}
      <button
        class="mb-4 text-sm text-destructive underline"
        onclick={() => mouseSpeed.refetch()}
      >
        Could not read mouse speed. Retry
      </button>
    {:else}
      <CommitSlider
        class="mb-4 max-w-md"
        title="Mouse movement speed"
        description="Applies to all four mouse movement bindings in this profile."
        committed={mouseSpeed.current?.profile === profile
          ? mouseSpeed.current.speed
          : undefined}
        disabled={changingSpeed ||
          mouseSpeed.loading ||
          mouseSpeed.current?.profile !== profile}
        min={1}
        max={16}
        step={1}
        display={(speed) => (speed > 0 ? `${speed * 125} counts/s` : "…")}
        onCommit={setMouseSpeed}
      />
    {/if}
  {/if}
  <KeycodeAccordion
    onKeycodeSelected={(keycode) => {
      if (key === null) return
      keymapQuery.set({ layer, offset: key, data: [keycode] })
      const index = allKeys.indexOf(key)
      remapState.key =
        index !== -1 && index + 1 < allKeys.length ? allKeys[index + 1] : null
    }}
  />
</FixedScrollArea>
