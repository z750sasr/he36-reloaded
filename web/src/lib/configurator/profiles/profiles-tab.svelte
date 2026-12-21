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
  import EllipsisVerticalIcon from "@lucide/svelte/icons/ellipsis-vertical"
  import FixedScrollArea from "$lib/components/fixed-scroll-area.svelte"
  import { Badge } from "$lib/components/ui/badge"
  import { Button } from "$lib/components/ui/button"
  import * as Dialog from "$lib/components/ui/dialog"
  import * as DropdownMenu from "$lib/components/ui/dropdown-menu"
  import { Input } from "$lib/components/ui/input"
  import { keyboardContext } from "$lib/keyboard"
  import { HE36_PROFILE_NAME_BYTES } from "$lib/libhmk/commands/he36-led"
  import { cn, type WithoutChildren } from "$lib/utils"
  import { toast } from "svelte-sonner"
  import type { HTMLAttributes } from "svelte/elements"
  import z from "zod"
  import { KeyboardConfig } from "../lib/keyboard-config.svelte"
  import { profileQueryContext } from "../queries/profile-query.svelte"

  const {
    class: className,
    ...props
  }: WithoutChildren<HTMLAttributes<HTMLDivElement>> = $props()

  const keyboard = keyboardContext.get()
  const { name, numProfiles, he36ProfileNames, he36PersistentSettings } =
    keyboard.metadata

  const profileQuery = profileQueryContext.get()
  const { current: currentProfile } = $derived(profileQuery.profile)
  const keyboardConfig = new KeyboardConfig(keyboard, (profile) =>
    profileQuery.refetchIfCurrent(profile),
  )
  let renameOpen = $state(false)
  let renameIndex = $state(0)
  let draftName = $state("")
  let renaming = $state(false)
  const nameTooLong = $derived(
    new TextEncoder().encode(draftName.trim()).length > HE36_PROFILE_NAME_BYTES,
  )

  function openRename(profile: number) {
    renameIndex = profile
    draftName = profileQuery.names.current?.[profile] ?? ""
    renameOpen = true
  }

  async function rename(event: SubmitEvent) {
    event.preventDefault()
    if (renaming || nameTooLong) return
    renaming = true
    try {
      await profileQuery.rename(renameIndex, draftName.trim())
      renameOpen = false
    } catch (error) {
      toast.error(String(error))
    } finally {
      renaming = false
    }
  }

  let fileRef: HTMLInputElement | null = $state(null)
  let anchorRef: HTMLAnchorElement | null = $state(null)

  const importProfile = async (profile: number) => {
    if (!fileRef) return
    fileRef.onchange = null
    fileRef.value = ""
    fileRef.onchange = async (e) => {
      const file = (e.target as HTMLInputElement).files?.[0]
      if (!file) return
      try {
        const json = JSON.parse(await file.text())
        await keyboardConfig.setConfig(profile, json)
        toast.success(`Imported ${profileQuery.nameFor(profile)}.`)
      } catch (err) {
        if (err instanceof SyntaxError) {
          toast.error("The selected file is not a valid JSON.")
        } else if (err instanceof RangeError) {
          toast.error(err.message)
        } else if (err instanceof z.ZodError) {
          toast.error(
            "The selected profile is incompatible or contains invalid settings. No changes were applied.",
          )
          console.error(z.treeifyError(err))
        } else {
          toast.error(
            `Import stopped. Some settings may already have changed. ${String(err)}`,
          )
        }
      }
    }
    fileRef.click()
  }

  const exportProfile = async (profile: number) => {
    if (!anchorRef) return
    try {
      const config = await keyboardConfig.getConfig(profile)
      const blob = new Blob([JSON.stringify(config)], {
        type: "application/json",
      })
      anchorRef.href = URL.createObjectURL(blob)
      anchorRef.download = `${name}-profile-${profile + Number(he36ProfileNames)}.json`
      anchorRef.click()
      toast.success(`Exported ${profileQuery.nameFor(profile)}.`)
    } catch (err) {
      if (err instanceof z.ZodError) {
        toast.error(
          "Unexpected keyboard configuration schema error. See console for details.",
        )
        console.error(z.treeifyError(err))
      } else {
        toast.error(String(err))
      }
    }
  }
</script>

<div
  class={cn("mx-auto flex size-full max-w-3xl flex-col", className)}
  {...props}
>
  <FixedScrollArea class="flex flex-col gap-4 p-4">
    <div class="grid shrink-0">
      <span class="font-semibold">Configure Profiles</span>
      <span class="text-sm text-muted-foreground">
        {#if he36PersistentSettings}
          You can switch profiles while editing. Use Save to keyboard to keep
          your changes after a restart.
        {:else}
          Import, export, and customize your keyboard profiles.
        {/if}
      </span>
    </div>
    <div class="grid grid-cols-2 gap-4">
      {#each { length: numProfiles }, profile (profile)}
        <div
          class="flex items-center gap-4 rounded-lg border bg-card p-4 text-card-foreground shadow-sm"
        >
          <div class="grid flex-1 truncate font-semibold">
            {profileQuery.nameFor(profile)}
          </div>
          <div class="flex shrink-0 items-center gap-2">
            {#if profile === currentProfile}
              <Badge>Active</Badge>
            {/if}
            <DropdownMenu.Root>
              <DropdownMenu.Trigger>
                {#snippet child({ props })}
                  <Button size="icon" variant="ghost" {...props}>
                    <EllipsisVerticalIcon />
                    <span class="sr-only">Open Menu</span>
                  </Button>
                {/snippet}
              </DropdownMenu.Trigger>
              <DropdownMenu.Content align="start" class="w-40">
                <DropdownMenu.Group>
                  {#if he36ProfileNames}
                    <DropdownMenu.Item onSelect={() => openRename(profile)}
                      >Rename</DropdownMenu.Item
                    >
                    {#if profile !== currentProfile}
                      <DropdownMenu.Item
                        disabled={profileQuery.switching}
                        onSelect={() => void profileQuery.select(profile)}
                        >Set active</DropdownMenu.Item
                      >
                    {/if}
                  {/if}
                  <DropdownMenu.Item onSelect={() => importProfile(profile)}>
                    Import
                  </DropdownMenu.Item>
                  <DropdownMenu.Item onSelect={() => exportProfile(profile)}>
                    Export
                  </DropdownMenu.Item>
                  <DropdownMenu.Sub>
                    <DropdownMenu.SubTrigger>
                      Duplicate From
                    </DropdownMenu.SubTrigger>
                    <DropdownMenu.SubContent>
                      {#each { length: numProfiles }, srcProfile (srcProfile)}
                        {#if srcProfile !== profile}
                          <DropdownMenu.Item
                            onSelect={() =>
                              profileQuery
                                .duplicateProfile({
                                  profile,
                                  srcProfile,
                                })
                                .catch((error) => toast.error(String(error)))}
                          >
                            {profileQuery.nameFor(srcProfile)}
                          </DropdownMenu.Item>
                        {/if}
                      {/each}
                    </DropdownMenu.SubContent>
                  </DropdownMenu.Sub>
                  <DropdownMenu.Item
                    onSelect={() =>
                      profileQuery
                        .resetProfile({ profile })
                        .catch((error) => toast.error(String(error)))}
                  >
                    Restore Default
                  </DropdownMenu.Item>
                </DropdownMenu.Group>
              </DropdownMenu.Content>
            </DropdownMenu.Root>
          </div>
        </div>
      {/each}
    </div>
  </FixedScrollArea>
</div>
<Dialog.Root bind:open={renameOpen}>
  <Dialog.Content>
    <form class="grid gap-4" onsubmit={rename}>
      <Dialog.Header>
        <Dialog.Title>Rename profile</Dialog.Title>
        <Dialog.Description
          >Use Save to keyboard to keep the name after power-off.</Dialog.Description
        >
      </Dialog.Header>
      <div class="grid gap-2">
        <label class="text-sm font-medium" for="profile-name"
          >Profile name</label
        >
        <Input
          id="profile-name"
          bind:value={draftName}
          placeholder="Profile {renameIndex + 1}"
          disabled={renaming}
        />
        {#if nameTooLong}
          <p class="text-sm text-destructive">Use up to 24 UTF-8 bytes.</p>
        {/if}
      </div>
      <Dialog.Footer>
        <Button
          type="button"
          variant="outline"
          onclick={() => (renameOpen = false)}
          disabled={renaming}>Cancel</Button
        >
        <Button type="submit" disabled={renaming || nameTooLong}>Rename</Button>
      </Dialog.Footer>
    </form>
  </Dialog.Content>
</Dialog.Root>
<input
  bind:this={fileRef}
  accept="application/json"
  aria-hidden="true"
  hidden
  type="file"
/>
<a bind:this={anchorRef} aria-hidden="true" hidden href="#0"></a>
