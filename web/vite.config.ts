import { sveltekit } from "@sveltejs/kit/vite"
import tailwindcss from "@tailwindcss/vite"
import { defineConfig } from "vite"

export default defineConfig({
  plugins: [tailwindcss(), sveltekit()],
  optimizeDeps: {
    // Stabilize the dev dependency cache before opening the lazy configurator.
    include: [
      "bits-ui",
      "clsx",
      "mode-watcher",
      "paneforge",
      "runed",
      "svelte-sonner",
      "tailwind-merge",
      "tailwind-variants",
      "zod",
    ],
    // Individual icons are small ESM modules and can be compiled on demand.
    exclude: ["@lucide/svelte"],
  },
})
