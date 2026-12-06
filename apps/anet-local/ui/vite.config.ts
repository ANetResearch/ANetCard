// ANet Local UI build. The bundle is served by the app from anetlocal://app/ (WKURLSchemeHandler), so every path is
// relative (base './'), every asset is local, and the target is the WebKit of macOS 14 (Safari 17; Tailwind 4 needs
// Safari 16.4 or later). No source maps in production.
import { resolve } from 'node:path'
import { defineConfig } from 'vite'
import react from '@vitejs/plugin-react'
import tailwindcss from '@tailwindcss/vite'

const root = import.meta.dirname

export default defineConfig({
  base: './',
  plugins: [react(), tailwindcss()],
  resolve: { alias: { '@': resolve(root, 'src') } },
  server: { host: '127.0.0.1', port: 5180, strictPort: true },
  preview: { host: '127.0.0.1', port: 4380, strictPort: true },
  build: {
    target: 'safari16.4',
    cssTarget: 'safari16.4',
    outDir: 'dist',
    emptyOutDir: true,
    sourcemap: false,
    assetsInlineLimit: 0,
    chunkSizeWarningLimit: 900,
  },
})
