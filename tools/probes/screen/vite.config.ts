/*
 * Bundles the screen probe page entry. The entry imports the TypeScript
 * sources under src/, which a static file server cannot serve.
 *
 * Output: tools/probes/screen/build/probe-screen.js
 *
 * Usage: node node_modules/vite/bin/vite.js build -c tools/probes/screen/vite.config.ts
 */

import { defineConfig } from 'vite';
import { resolve } from 'node:path';

const repoRoot = resolve(__dirname, '../..');

export default defineConfig({
  root: repoRoot,

  resolve: {
    alias: {
      '@': resolve(repoRoot, 'src'),
    },
  },

  build: {
    target: 'es2022',
    outDir: resolve(__dirname, 'build'),
    emptyOutDir: true,
    sourcemap: true,
    lib: {
      entry: resolve(__dirname, 'main.ts'),
      formats: ['es'],
      fileName: () => 'probe-screen.js',
    },
  },
});
