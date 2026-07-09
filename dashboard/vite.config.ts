import { defineConfig } from 'vite'
import { devtools } from '@tanstack/devtools-vite'

import { tanstackStart } from '@tanstack/react-start/plugin/vite'

import viteReact from '@vitejs/plugin-react'
import tailwindcss from '@tailwindcss/vite'
import { nitro } from 'nitro/vite'

const config = defineConfig({
  resolve: { tsconfigPaths: true },
  plugins: [
    devtools(),
    // node-server preset produces a standalone Node server at
    // .output/server/index.mjs, run via `pnpm start` or in the Docker image.
    nitro({ config: { preset: 'node-server' } }),
    tailwindcss(),
    tanstackStart(),
    viteReact(),
  ],
})

export default config
