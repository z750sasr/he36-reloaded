<script lang="ts">
  import Switch from "$lib/components/switch.svelte"
  import { Button } from "$lib/components/ui/button"
  import { keyboardContext } from "$lib/keyboard"
  import { resource } from "runed"
  import { toast } from "svelte-sonner"

  const { active }: { active: boolean } = $props()
  const keyboard = keyboardContext.get()
  const supported =
    !keyboard.demo &&
    keyboard.metadata.he36InputSuppression &&
    !!keyboard.he36InputSuppression
  let changing = $state(false)

  const suppression = resource(
    () => active && supported,
    async (enabled, _, { signal }) => {
      if (!enabled) return
      const actual = await keyboard.he36InputSuppression?.()
      signal.throwIfAborted()
      return actual
    },
  )

  async function change(enabled: boolean) {
    if (changing || !keyboard.he36InputSuppression) return
    changing = true
    try {
      suppression.mutate(await keyboard.he36InputSuppression(enabled))
    } catch (error) {
      toast.error(String(error))
      await suppression.refetch()
    } finally {
      changing = false
    }
  }
</script>

{#if supported}
  <Switch
    id="suppress-keyboard-input"
    title="Suppress all input"
    description="Pause keyboard, mouse, media, and gamepad output while Hall readings and WebHID stay active. Turn this off to resume input."
    bind:checked={
      () => suppression.current ?? false, (enabled) => void change(enabled)
    }
    disabled={changing || suppression.current === undefined}
  />
  {#if suppression.error}
    <Button
      class="w-fit"
      variant="outline"
      size="sm"
      onclick={() => suppression.refetch()}
    >
      Retry input suppression
    </Button>
  {/if}
{/if}
