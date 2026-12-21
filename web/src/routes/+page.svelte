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
  import CableIcon from "@lucide/svelte/icons/cable"
  import ShapesIcon from "@lucide/svelte/icons/shapes"
  import { resolve } from "$app/paths"
  import screenshotDark from "$lib/assets/screenshot-dark.png"
  import screenshot from "$lib/assets/screenshot.png"
  import Footer from "$lib/components/footer.svelte"
  import { Button } from "$lib/components/ui/button"
  import type { Keyboard } from "$lib/keyboard"
  import { selectHMKDevice } from "$lib/keyboard/device"
  import { onMount } from "svelte"
  import { toast } from "svelte-sonner"

  let keyboard: Keyboard | null = $state(null)
  let Configurator =
    $state<typeof import("$lib/configurator/configurator.svelte").default>()
  let ready = $state(false)
  let connecting = $state(false)
  let connectionMessage = $state("")

  onMount(() => {
    ready = true
  })

  const handleConnect = async () => {
    if (connecting) return
    connecting = true
    connectionMessage = ""
    try {
      // Select the device while the browser still has the click's activation.
      const device = await selectHMKDevice()
      if (!device) {
        connectionMessage =
          "No keyboard selected. Choose your libhmk keyboard in the device picker."
        return
      }
      const [
        { connect },
        { default: ConfiguratorView },
        { latestFirmwareVersion },
      ] = await Promise.all([
        import("$lib/keyboard/hmk-keyboard.svelte"),
        import("$lib/configurator/configurator.svelte"),
        import("$lib/libhmk"),
      ])
      Configurator = ConfiguratorView
      keyboard = await connect(device, ({ metadata: { name } }) => {
        toast.success(`${name} disconnected.`)
        keyboard = null
      })
      let message = `Successfully connected to ${keyboard.metadata.name}.`
      if (keyboard.version < latestFirmwareVersion(keyboard.metadata)) {
        message += " Newer version of the firmware is available."
      }
      toast.success(message)
    } catch (err) {
      connectionMessage = err instanceof Error ? err.message : String(err)
    } finally {
      connecting = false
    }
  }
</script>

{#if keyboard && Configurator}
  <Configurator {keyboard} />
{:else}
  <main class="py-24">
    <div class="mx-auto max-w-7xl px-6">
      <div class="mx-auto max-w-2xl text-center">
        <h1 class="text-5xl font-semibold tracking-tight">hmkconf</h1>
        <p class="mt-4 text-lg font-medium text-wrap text-muted-foreground">
          A web-based configurator for libhmk keyboards. Customize keyboard
          bindings, adjust actuation points, enable Rapid Trigger, and more.
        </p>
        <div class="mt-6 flex items-center justify-center gap-4">
          <Button
            onclick={handleConnect}
            disabled={!ready || connecting}
            size="lg"
          >
            <CableIcon />
            {connecting ? "Connecting…" : "Connect Keyboard"}
          </Button>
          <Button href={resolve("/demo")} size="lg" variant="outline">
            <ShapesIcon /> Try Demo
          </Button>
        </div>
        <a
          class="mt-4 inline-block text-sm text-muted-foreground underline"
          href={resolve("/recovery")}>HE36 USB recovery</a
        >
        <p
          aria-live="polite"
          class="mt-4 text-sm text-muted-foreground"
          hidden={!connectionMessage}
        >
          {connectionMessage}
        </p>
      </div>
      <div class="mt-16 grid place-items-center">
        <div class="overflow-hidden rounded-xl border shadow-md">
          <img
            class="dark:hidden"
            alt="Screenshot"
            src={screenshot}
            width="1024"
            height="768"
          />
          <img
            class="not-dark:hidden"
            alt="Screenshot"
            src={screenshotDark}
            width="1024"
            height="768"
          />
        </div>
      </div>
    </div>
  </main>
  <Footer />
{/if}
