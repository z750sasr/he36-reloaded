import staticAdapter from "@sveltejs/adapter-static"
import vercelAdapter from "@sveltejs/adapter-vercel"
import { vitePreprocess } from "@sveltejs/vite-plugin-svelte"

const pagesBase = process.env.PAGES_BASE_PATH

/** @type {import('@sveltejs/kit').Config} */
const config = {
  preprocess: vitePreprocess(),
  kit:
    pagesBase === undefined
      ? { adapter: vercelAdapter() }
      : {
          adapter: staticAdapter(),
          paths: { base: pagesBase },
        },
}

export default config
