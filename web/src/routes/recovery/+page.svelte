<script lang="ts">
  import ArrowLeftIcon from "@lucide/svelte/icons/arrow-left"
  import CheckIcon from "@lucide/svelte/icons/check"
  import ChevronRightIcon from "@lucide/svelte/icons/chevron-right"
  import CircuitBoardIcon from "@lucide/svelte/icons/circuit-board"
  import FileUpIcon from "@lucide/svelte/icons/file-up"
  import ShieldCheckIcon from "@lucide/svelte/icons/shield-check"
  import UsbIcon from "@lucide/svelte/icons/usb"
  import { base, resolve } from "$app/paths"
  import ThemeSwitcher from "$lib/components/theme-switcher.svelte"
  import { Button } from "$lib/components/ui/button"
  import type { Keyboard } from "$lib/keyboard"
  import { Commander } from "$lib/keyboard/commander"
  import { selectHMKDevice } from "$lib/keyboard/device"
  import { connect as connectKeyboard } from "$lib/keyboard/hmk-keyboard.svelte"
  import { HMK_Command } from "$lib/libhmk/commands"
  import { onMount } from "svelte"
  import {
    capacity,
    downloadFirmware,
    firmwareLabel,
    latestFirmware,
    validateImage,
    validateImageSize,
    type BundledFirmware,
  } from "./firmware"

  const pageSize = 256
  let device = $state<HIDDevice>()
  let fileInput = $state<HTMLInputElement>()
  let image = $state<Uint8Array>()
  let fileName = $state("")
  let selectedFirmware = $state<BundledFirmware["filename"]>()
  let operation = $state<
    "image" | "bootloader" | "connect" | "install" | "restart"
  >()
  const busy = $derived(operation !== undefined)
  let ready = $state(false)
  let progress = $state(0)
  let finished = $state(false)
  let canRestart = $state(false)
  let restarted = $state(false)
  let enteringRecovery = $state(false)
  let error = $state("")

  function word(value: number) {
    return [
      value & 255,
      (value >>> 8) & 255,
      (value >>> 16) & 255,
      value >>> 24,
    ]
  }

  function checksum(bytes: Uint8Array) {
    let crc = 0xffffffff
    for (const byte of bytes) {
      crc ^= byte
      for (let bit = 0; bit < 8; bit++)
        crc = (crc >>> 1) ^ (0xedb88320 & -(crc & 1))
    }
    return (crc ^ 0xffffffff) >>> 0
  }

  async function selectImage(
    name: string,
    read?: () => Promise<ArrayBuffer>,
    firmwarePath?: BundledFirmware["filename"],
  ) {
    if (busy) return
    image = undefined
    fileName = ""
    selectedFirmware = undefined
    finished = false
    restarted = false
    progress = 0
    error = ""
    if (!read) return
    operation = "image"
    try {
      const bytes = new Uint8Array(await read())
      validateImage(bytes)
      image = bytes
      fileName = name
      selectedFirmware = firmwarePath
    } catch (reason) {
      error = String(reason)
    } finally {
      operation = undefined
    }
  }

  function selectFile(file: File | undefined) {
    return selectImage(
      file?.name ?? "",
      file &&
        (async () => {
          validateImageSize(file.size)
          return file.arrayBuffer()
        }),
    )
  }

  let firmware = $state<BundledFirmware>()
  let checking = $state(false)
  let unavailable = $state(false)

  async function refreshFirmware() {
    // A refresh never replaces an image already selected for installation.
    if (busy || checking) return
    checking = true
    try {
      firmware = await latestFirmware(base)
      unavailable = false
    } catch {
      firmware = undefined
      unavailable = true
    } finally {
      checking = false
    }
  }

  onMount(() => {
    void refreshFirmware()
  })

  function selectBundledFirmware(release: BundledFirmware) {
    if (busy) return
    if (fileInput) fileInput.value = ""
    return selectImage(
      release.filename,
      () => downloadFirmware(base, release),
      release.filename,
    )
  }

  async function enterBootloader() {
    if (busy || ready) return
    operation = "bootloader"
    error = ""
    enteringRecovery = false
    let keyboard: Keyboard | undefined
    try {
      const selected = await selectHMKDevice({
        vendorId: 0x1209,
        productId: 0x0001,
      })
      if (!selected) return
      keyboard = await connectKeyboard(selected)
      if (!keyboard.metadata.he36Foundation || !keyboard.enterRecovery)
        throw new Error("Select an HE36 running Foundation firmware.")
      await keyboard.enterRecovery()
      enteringRecovery = true
    } catch (reason) {
      error = String(reason)
    } finally {
      await keyboard?.disconnect().catch(console.error)
      operation = undefined
    }
  }

  async function connect() {
    if (busy) return
    error = ""
    ready = false
    canRestart = false
    restarted = false
    operation = "connect"
    let commander: Commander | undefined
    let attempted: HIDDevice | undefined
    try {
      if (!navigator.hid)
        throw new Error("Open this page in a browser that supports WebHID.")
      const [selected] = await navigator.hid.requestDevice({
        filters: [
          { vendorId: 0x1209, productId: 0x0002, usagePage: 0xff00, usage: 1 },
        ],
      })
      if (!selected) return
      if (device !== selected) finished = false
      if (device?.opened && device !== selected) await device.close()
      device = attempted = selected
      if (!selected.opened) await selected.open()
      commander = new Commander(selected)
      const info = await commander.sendCommand({
        command: HMK_Command.HE36_UPDATE_INFO,
      })
      if (
        info.getUint8(0) ||
        new TextDecoder().decode(
          new Uint8Array(info.buffer, info.byteOffset + 1, 4),
        ) !== "HE36" ||
        info.getUint8(5) !== 1 ||
        info.getUint32(6, true) !== capacity
      )
        throw new Error(
          "The selected USB device is not the HE36 Foundation recovery device.",
        )
      ready = true
      enteringRecovery = false
      canRestart = !!(info.getUint8(10) & 1)
      if (canRestart) finished = info.getUint8(11) === 1
    } catch (reason) {
      error =
        reason instanceof Error && reason.message === "Command timed out."
          ? "The HE36 Recovery device opened but did not reply to the identification command. Firmware upload has not started."
          : String(reason)
    } finally {
      await commander?.clear()
      if (!ready && attempted?.opened)
        await attempted.close().catch(console.error)
      operation = undefined
    }
  }

  async function install() {
    const bytes = image
    if (!ready || !device?.opened || !bytes || busy) return
    operation = "install"
    finished = false
    progress = 0
    error = ""
    const commander = new Commander(device)
    async function send(command: HMK_Command, payload: number[] = []) {
      const reply = await commander.sendCommand({
        command,
        payload,
        timeout: 10000,
      })
      if (reply.getUint8(0))
        throw new Error(
          "Firmware update failed (status " + reply.getUint8(0) + ").",
        )
      return reply
    }
    try {
      await send(HMK_Command.HE36_UPDATE_BEGIN, [
        ...word(bytes.length),
        ...word(checksum(bytes)),
      ])
      for (let offset = 0; offset < bytes.length;) {
        const count = Math.min(
          58,
          bytes.length - offset,
          pageSize - (offset % pageSize),
        )
        const part = bytes.subarray(offset, offset + count)
        const reply = await send(HMK_Command.HE36_UPDATE_WRITE, [
          ...word(offset),
          count,
          ...part,
        ])
        offset += count
        if (reply.getUint32(1, true) !== offset)
          throw new Error("Firmware update offset mismatch.")
        progress = offset
      }
      await send(HMK_Command.HE36_UPDATE_FINISH)
      finished = true
    } catch (reason) {
      error = String(reason) + " Reconnect recovery and start again."
      ready = false
    } finally {
      await commander.clear()
      operation = undefined
    }
  }

  async function restart() {
    if (!canRestart || !finished || !ready || !device?.opened || busy) return
    operation = "restart"
    error = ""
    const commander = new Commander(device)
    try {
      const reply = await commander.sendCommand({
        command: HMK_Command.HE36_UPDATE_RESTART,
      })
      if (reply.getUint8(0) !== 0)
        throw new Error("Recovery could not restart the keyboard.")
      restarted = true
      ready = false
    } catch (reason) {
      error = String(reason)
    } finally {
      await commander.clear()
      operation = undefined
    }
  }

  function preventReload(event: BeforeUnloadEvent) {
    if (busy) event.preventDefault()
  }

  $effect(() => {
    const hid = navigator.hid
    const disconnected = (event: HIDConnectionEvent) => {
      if (event.device === device) ready = false
    }
    hid?.addEventListener("disconnect", disconnected)
    return () => {
      hid?.removeEventListener("disconnect", disconnected)
      if (device?.opened) void device.close()
    }
  })
</script>

<svelte:window onbeforeunload={preventReload} onfocus={refreshFirmware} />

<svelte:head>
  <title>HE36 USB recovery · hmkconf</title>
</svelte:head>

<main
  class="device-workspace mx-auto grid w-full max-w-6xl gap-5 px-4 pt-5 pb-10 sm:px-7 sm:pt-8"
>
  <div class="flex min-h-9 items-center justify-between gap-3">
    {#if !busy}
      <a
        href={resolve("/")}
        class="inline-flex min-h-9 items-center gap-2 rounded-md px-1 text-sm font-medium text-muted-foreground transition-colors hover:text-foreground focus-visible:ring-2 focus-visible:ring-ring motion-reduce:transition-none"
      >
        <ArrowLeftIcon class="size-4" aria-hidden="true" /> Configurator
      </a>
    {/if}
    <div class="ml-auto"><ThemeSwitcher /></div>
  </div>

  <header class="workspace-banner">
    <div class="flex items-start gap-4">
      <span class="workspace-icon"
        ><CircuitBoardIcon class="size-5" aria-hidden="true" /></span
      >
      <div class="min-w-0 space-y-1">
        <h1 class="text-2xl font-semibold tracking-tight sm:text-3xl">
          HE36 USB recovery
        </h1>
        <p class="max-w-lg text-sm leading-relaxed text-muted-foreground">
          Connect in recovery mode, choose an application build, and install it
          over USB.
        </p>
      </div>
    </div>
    <div
      class="flex items-center gap-2 rounded-full border bg-card px-3 py-1.5 text-sm font-medium"
      role="status"
    >
      <span
        class={[
          "size-2 rounded-full",
          ready ? "bg-emerald-600 dark:bg-emerald-400" : "bg-muted-foreground",
        ]}
        aria-hidden="true"
      ></span>
      {ready
        ? "Recovery connected"
        : enteringRecovery
          ? "Waiting for recovery"
          : restarted
            ? "Restarting"
            : "Recovery disconnected"}
    </div>
  </header>

  <div
    class="grid items-start gap-5 md:grid-cols-[minmax(0,1.65fr)_minmax(0,1fr)]"
  >
    <div class="grid min-w-0 gap-5">
      <section
        class="workspace-panel grid gap-4 p-4 sm:p-5"
        aria-labelledby="recovery-device-heading"
      >
        <div class="flex items-center gap-3">
          <UsbIcon class="size-5 text-muted-foreground" aria-hidden="true" />
          <h2 id="recovery-device-heading" class="text-base font-semibold">
            Connect the keyboard
          </h2>
        </div>
        <p class="text-sm leading-relaxed text-muted-foreground">
          {#if ready}
            HE36 Foundation recovery is ready.
          {:else if enteringRecovery}
            Select <strong>HE36 Recovery</strong> in the browser’s device picker.
          {:else}
            Use <strong>Save to keyboard</strong> in the configurator before entering
            recovery. Unsaved edits are lost on restart.
          {/if}
        </p>
        <div class="flex flex-wrap gap-2">
          <Button
            variant={ready ? "outline" : "default"}
            class="min-h-11 whitespace-normal"
            onclick={connect}
            disabled={busy}
          >
            {operation === "connect"
              ? "Connecting…"
              : ready
                ? "Reconnect recovery device"
                : "Connect recovery device"}
          </Button>
          <Button
            variant="outline"
            class="min-h-11 whitespace-normal"
            onclick={enterBootloader}
            disabled={busy || ready}
          >
            {operation === "bootloader"
              ? "Entering bootloader…"
              : "Enter bootloader from normal mode"}
          </Button>
        </div>
      </section>

      <section
        class="workspace-panel grid gap-4 p-4 sm:p-5"
        aria-labelledby="firmware-heading"
      >
        <div class="flex items-center justify-between gap-3">
          <h2 id="firmware-heading" class="text-base font-semibold">
            Choose firmware
          </h2>
          <Button
            variant="outline"
            size="sm"
            disabled={busy || checking}
            onclick={refreshFirmware}
          >
            {checking ? "Checking…" : "Check for updates"}
          </Button>
        </div>
        <div class="grid gap-2" aria-live="polite">
          {#if firmware}
            {@const release = firmware}
            {@const selected = selectedFirmware === release.filename}
            <button
              type="button"
              class="grid min-h-16 w-full cursor-pointer grid-cols-[auto_minmax(0,1fr)_auto] items-center gap-3 rounded-lg border px-3 py-2.5 text-left transition-colors hover:bg-muted/50 focus-visible:ring-2 focus-visible:ring-ring focus-visible:outline-none disabled:cursor-default disabled:opacity-65 aria-pressed:border-[var(--workspace-accent)] aria-pressed:bg-muted/60 motion-reduce:transition-none"
              aria-pressed={selected}
              disabled={busy}
              onclick={() => selectBundledFirmware(release)}
            >
              <CircuitBoardIcon
                class="size-4 text-muted-foreground"
                aria-hidden="true"
              />
              <span>
                <span class="block text-sm font-semibold"
                  >HE36 firmware {release.version}</span
                >
                <span
                  class="mt-0.5 block text-sm leading-snug text-muted-foreground"
                  >{firmwareLabel(release)} · {release.size.toLocaleString(
                    "en-US",
                  )} bytes · SHA-256
                  {release.sha256.slice(0, 8)}</span
                >
              </span>
              {#if selected}
                <CheckIcon
                  class="size-4 text-[var(--workspace-accent)]"
                  aria-hidden="true"
                />
              {:else}
                <ChevronRightIcon
                  class="size-4 text-muted-foreground"
                  aria-hidden="true"
                />
              {/if}
            </button>
          {:else if unavailable}
            <p class="text-sm text-muted-foreground">
              The latest build is unavailable. Check again or choose a local
              application BIN.
            </p>
          {/if}
        </div>
        <div class="grid gap-2 border-t pt-3">
          <label
            for="application-bin"
            class="flex items-center gap-2 text-sm font-medium"
          >
            <FileUpIcon
              class="size-4 text-muted-foreground"
              aria-hidden="true"
            /> Use your own application BIN
          </label>
          <input
            id="application-bin"
            class="min-h-11 w-full min-w-0 rounded-md border bg-background p-1 text-sm text-muted-foreground file:mr-2 file:cursor-pointer file:rounded-sm file:border-0 file:bg-muted file:px-3 file:py-2 file:font-medium file:text-foreground focus-visible:ring-2 focus-visible:ring-ring disabled:opacity-60"
            bind:this={fileInput}
            type="file"
            accept=".bin"
            disabled={busy}
            onchange={(event) => selectFile(event.currentTarget.files?.[0])}
          />
        </div>
      </section>
    </div>

    <section
      class="workspace-panel grid min-w-0 gap-4 p-4 sm:p-5"
      aria-labelledby="install-heading"
    >
      <div class="flex items-center gap-3">
        <span class="workspace-icon"
          ><ShieldCheckIcon class="size-5" aria-hidden="true" /></span
        >
        <h2 id="install-heading" class="text-base font-semibold">
          Install firmware
        </h2>
      </div>
      <dl class="divide-y rounded-lg border bg-muted/25 px-3 text-sm">
        <div class="flex items-baseline justify-between gap-3 py-3">
          <dt class="text-muted-foreground">Device</dt>
          <dd class="text-right font-medium">
            {ready ? "HE36 Recovery" : "Disconnected"}
          </dd>
        </div>
        <div class="flex items-baseline justify-between gap-3 py-3">
          <dt class="text-muted-foreground">Image</dt>
          <dd class="min-w-0 text-right font-medium wrap-anywhere">
            {fileName ||
              (operation === "image" ? "Checking image…" : "Select firmware")}
          </dd>
        </div>
        {#if image}
          <div class="flex items-baseline justify-between gap-3 py-3">
            <dt class="text-muted-foreground">Size</dt>
            <dd class="font-mono">{(image.length / 1024).toFixed(1)} KiB</dd>
          </div>
        {/if}
      </dl>
      {#if restarted}
        <p class="text-sm" role="status">
          Keyboard restarting. Reconnect it in the configurator.
        </p>
      {:else if finished}
        <p class="text-sm" role="status">
          Firmware verified. {canRestart
            ? "Restart the keyboard to start it."
            : "Unplug and reconnect the keyboard to start it."}
        </p>
        {#if canRestart}
          <Button class="min-h-11" onclick={restart} disabled={!ready || busy}>
            {operation === "restart" ? "Restarting…" : "Restart keyboard"}
          </Button>
        {/if}
      {:else}
        <Button
          class="min-h-11 whitespace-normal"
          onclick={install}
          disabled={!ready || !image || busy}
        >
          {operation === "install"
            ? "Installing firmware…"
            : "Install firmware"}
        </Button>
        <p class="text-sm leading-relaxed text-muted-foreground">
          Keep the keyboard connected until installation and verification
          finish.
        </p>
      {/if}
      {#if image && (operation === "install" || progress > 0)}
        <div class="grid gap-1.5">
          <div class="flex items-center justify-between gap-2 text-sm">
            <span
              >{finished || restarted
                ? "Upload complete"
                : error
                  ? "Upload interrupted"
                  : progress === image.length
                    ? "Verifying firmware…"
                    : "Uploading firmware…"}</span
            >
            <span class="font-mono"
              >{Math.floor((progress / image.length) * 100)}%</span
            >
          </div>
          <progress
            class="h-2 w-full accent-[var(--workspace-accent)]"
            value={progress}
            max={image.length}
            aria-label="Firmware upload progress"
          ></progress>
        </div>
      {/if}
      {#if error}
        <p
          role="alert"
          class="rounded-lg border border-destructive/30 bg-destructive/5 p-3 text-sm leading-relaxed wrap-anywhere text-destructive"
        >
          {error}
        </p>
      {/if}
    </section>
  </div>
</main>
