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
  import { goto } from "$app/navigation"
  import { resolve } from "$app/paths"
  import FixedScrollArea from "$lib/components/fixed-scroll-area.svelte"
  import Switch from "$lib/components/switch.svelte"
  import { Button } from "$lib/components/ui/button"
  import * as Dialog from "$lib/components/ui/dialog"
  import * as Select from "$lib/components/ui/select"
  import { keyboardContext } from "$lib/keyboard"
  import { isFeatureAvailable } from "$lib/libhmk"
  import type { HE36DiagnosticGroup } from "$lib/libhmk/commands/he36-diagnostics"
  import {
    he36PollingRates,
    type HE36PollingRate,
  } from "$lib/libhmk/commands/he36-polling"
  import { cn, type WithoutChildren } from "$lib/utils"
  import { resource } from "runed"
  import { toast } from "svelte-sonner"
  import type { HTMLAttributes } from "svelte/elements"
  import { globalStateContext, persistedStateContext } from "../context.svelte"
  import { optionsQueryContext } from "../queries/options-query.svelte"
  import { profileQueryContext } from "../queries/profile-query.svelte"
  import UsbStatus from "./usb-status.svelte"

  const {
    class: className,
    ...props
  }: WithoutChildren<HTMLAttributes<HTMLDivElement>> = $props()

  const keyboard = keyboardContext.get()
  const {
    demo,
    version,
    metadata: { usbHighSpeed, he36UsbPolling },
  } = keyboard

  const profileQuery = profileQueryContext.get()
  const optionsQuery = optionsQueryContext.get()
  const { current: options } = $derived(optionsQuery.options)
  const globalState = globalStateContext.get()
  const preferences = persistedStateContext.get()
  const polling = resource(
    () => globalState.tab === "settings",
    async (active, _, { signal }) => {
      if (!active || !he36UsbPolling) return
      const status = await keyboard.usbPolling?.()
      signal.throwIfAborted()
      return status
    },
  )
  let diagnostics = $state<HE36DiagnosticGroup[] | null>(null)
  let diagnosticsBusy = $state(false)
  let diagnosticsError = $state("")
  const formatDiagnostic = new Intl.NumberFormat(undefined, {
    maximumFractionDigits: 2,
  })

  async function refreshDiagnostics() {
    if (!keyboard.he36Diagnostics || diagnosticsBusy) return
    diagnosticsBusy = true
    diagnosticsError = ""
    try {
      diagnostics = await keyboard.he36Diagnostics()
    } catch (error) {
      diagnosticsError = String(error)
    } finally {
      diagnosticsBusy = false
    }
  }

  let startingRecovery = $state(false)
  async function startRecovery() {
    if (!keyboard.enterRecovery || startingRecovery) return
    startingRecovery = true
    try {
      await keyboard.enterRecovery()
      await goto(resolve("/recovery"))
    } catch (reason) {
      toast.error(String(reason))
      startingRecovery = false
    }
  }

  let changingPolling = $state(false)
  async function changePolling(rate: HE36PollingRate) {
    if (changingPolling || !keyboard.usbPolling) return
    changingPolling = true
    try {
      polling.mutate(await keyboard.usbPolling(rate))
      optionsQuery.options.refetch()
    } catch (error) {
      toast.error(String(error))
      await polling.refetch()
    } finally {
      changingPolling = false
    }
  }
</script>

<div
  class={cn("mx-auto flex size-full max-w-3xl flex-col", className)}
  {...props}
>
  <FixedScrollArea class="flex flex-col gap-4 p-4">
    {#if keyboard.serial}
      <dl class="grid gap-1 text-sm">
        <dt class="font-semibold">Serial number</dt>
        <dd><code class="break-all select-all">{keyboard.serial}</code></dd>
      </dl>
    {/if}
    {#if keyboard.metadata.he36LedConfig}
      <div class="grid gap-2 text-sm">
        <label class="font-semibold" for="keyboard-logo">Keyboard logo</label>
        <Select.Root
          type="single"
          bind:value={
            () => preferences.current.keyboardLogo,
            (value) => {
              if (value === "black" || value === "white") {
                preferences.current = {
                  ...preferences.current,
                  keyboardLogo: value,
                }
              }
            }
          }
        >
          <Select.Trigger id="keyboard-logo" class="w-32" size="sm">
            {preferences.current.keyboardLogo === "white" ? "White" : "Black"}
          </Select.Trigger>
          <Select.Content>
            <Select.Item value="black">Black</Select.Item>
            <Select.Item value="white">White</Select.Item>
          </Select.Content>
        </Select.Root>
      </div>
    {/if}
    {#if he36UsbPolling}
      <div class="grid gap-2 text-sm">
        <label for="he36-polling-rate" class="font-semibold"
          >USB polling rate</label
        >
        <select
          id="he36-polling-rate"
          class="w-fit rounded-md border bg-background px-3 py-2 disabled:opacity-50"
          value={polling.current?.requested ?? ""}
          disabled={!polling.current || polling.loading || changingPolling}
          onchange={(event) =>
            changePolling(Number(event.currentTarget.value) as HE36PollingRate)}
        >
          <option value="" disabled>Reading rate…</option>
          {#each he36PollingRates as rate (rate)}
            <option value={rate}>{rate} Hz</option>
          {/each}
        </select>
        {#if polling.error}
          <button
            class="w-fit text-destructive underline"
            onclick={() => polling.refetch()}
          >
            Could not read the polling rate. Retry
          </button>
        {:else if polling.current}
          <p class="text-muted-foreground">
            Current USB interval: {polling.current.active} Hz
            {#if !polling.current.highSpeed}
              · Full Speed is limited to 1000 Hz{/if}
          </p>
        {/if}
        <p class="text-muted-foreground">
          Save to keyboard, then restart to apply. Applies to keyboard, mouse,
          and XInput across all profiles.
        </p>
      </div>
    {:else if usbHighSpeed && isFeatureAvailable("pollingRateSwitch", version)}
      <Switch
        bind:checked={
          () => options?.highPollingRateEnabled ?? false,
          (v) =>
            options &&
            optionsQuery.set({
              data: { ...options, highPollingRateEnabled: v },
            })
        }
        id="8000hz-polling-rate"
        title="8000Hz Polling Rate"
        description="Enable the 8000Hz polling rate for faster response times, but may increase the CPU usage of the host device. Restart the keyboard to apply changes. This setting applies globally across all profiles."
      />
    {/if}
    {#if keyboard.metadata.he36UsbStatusPages}
      <UsbStatus active={globalState.tab === "settings"} />
    {/if}
    {#if keyboard.metadata.he36TransportDiagnostics}
      <section class="grid gap-3 rounded-lg border p-4">
        <div class="flex flex-wrap items-center justify-between gap-2">
          <h3 class="text-sm font-semibold">Diagnostics</h3>
          <Button
            variant="outline"
            size="sm"
            disabled={diagnosticsBusy}
            onclick={refreshDiagnostics}
          >
            {diagnosticsBusy ? "Reading..." : "Refresh diagnostics"}
          </Button>
        </div>
        <p class="text-sm text-muted-foreground">
          Read-only snapshot. Counts are since boot. Scan rates use a short
          sample window.
        </p>
        {#if diagnosticsError}
          <p class="text-sm text-destructive" role="alert">
            {diagnosticsError}
          </p>
        {/if}
        {#each diagnostics ?? [] as group (group.title)}
          <details class="rounded-md border p-3">
            <summary class="cursor-pointer text-sm font-medium"
              >{group.title}</summary
            >
            <dl
              class="mt-2 grid grid-cols-[1fr_auto] gap-x-4 gap-y-1 text-sm tabular-nums"
            >
              {#each group.readings as [label, value, unit] (label)}
                <dt>{label}</dt>
                <dd class="text-right">
                  {formatDiagnostic.format(value)}{unit ? " " + unit : ""}
                </dd>
              {/each}
            </dl>
          </details>
        {/each}
      </section>
    {/if}
    <div class="flex flex-col gap-2">
      <div class="grid text-sm text-wrap">
        <span class="font-semibold">Restart Keyboard</span>
        <span class="text-muted-foreground">
          The keyboard will disconnect and reconnect. No changes will be made to
          your keyboard settings.
        </span>
      </div>
      <div>
        <Button
          disabled={demo}
          onclick={() => keyboard.reboot()}
          size="sm"
          variant="outline"
        >
          Restart Keyboard
        </Button>
      </div>
    </div>
    <div class="flex flex-col gap-2">
      <div class="grid text-sm text-wrap">
        <span class="font-semibold"
          >{keyboard.metadata.he36Foundation
            ? "USB recovery"
            : "Enter Bootloader Mode"}</span
        >
        <span class="text-muted-foreground">
          {#if keyboard.metadata.he36Foundation}
            Save any pending changes before entering recovery to install
            firmware from the browser.
          {:else}
            The keyboard will restart and enter bootloader mode if it is
            supported by the firmware.
          {/if}
        </span>
      </div>
      <div>
        <Button
          disabled={demo || startingRecovery}
          onclick={() =>
            keyboard.metadata.he36Foundation
              ? startRecovery()
              : keyboard.bootloader()}
          size="sm"
          variant="outline"
        >
          {keyboard.metadata.he36Foundation
            ? startingRecovery
              ? "Entering recovery…"
              : "Enter USB recovery"
            : "Enter Bootloader Mode"}
        </Button>
      </div>
    </div>
    <div class="flex flex-col gap-2">
      <div class="grid text-sm text-wrap">
        <span class="font-semibold">Factory Reset</span>
        <span class="text-muted-foreground">
          Revert the keyboard to its factory settings defined by the firmware.
          All user data and settings will be lost.
        </span>
      </div>
      <div>
        <Dialog.Root>
          <Dialog.Trigger>
            {#snippet child({ props })}
              <Button
                disabled={demo}
                size="sm"
                variant="destructive"
                {...props}
              >
                Factory Reset
              </Button>
            {/snippet}
          </Dialog.Trigger>
          <Dialog.Content>
            <Dialog.Header>
              <Dialog.Title>Factory Reset?</Dialog.Title>
              <Dialog.Description>
                Are you sure you want to factory reset your keyboard?
              </Dialog.Description>
            </Dialog.Header>
            <Dialog.Footer>
              <Dialog.Close>
                {#snippet child({ props })}
                  <Button size="sm" variant="outline" {...props}>Cancel</Button>
                {/snippet}
              </Dialog.Close>
              <Dialog.Close
                onclick={() =>
                  profileQuery
                    .factoryReset()
                    .catch((error) => toast.error(String(error)))}
              >
                {#snippet child({ props })}
                  <Button size="sm" variant="destructive" {...props}>
                    Factory Reset
                  </Button>
                {/snippet}
              </Dialog.Close>
            </Dialog.Footer>
          </Dialog.Content>
        </Dialog.Root>
      </div>
    </div>
  </FixedScrollArea>
</div>
