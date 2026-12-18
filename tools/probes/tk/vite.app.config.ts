/*
 * Bundles the application-path worker entry so the probe page can load
 * it as a module Worker. The entry imports the TypeScript sources under
 * src/, which a static file server cannot serve.
 *
 * Output: tools/probes/tk/app-build/app-path.js
 *
 * Usage: node node_modules/vite/bin/vite.js build -c tools/probes/tk/vite.app.config.ts
 */

import { defineConfig } from 'vite';
import { resolve } from 'node:path';

const repoRoot = resolve(__dirname, '../../..');

export default defineConfig({
  root: repoRoot,

  resolve: {
    alias: {
      '@': resolve(repoRoot, 'src'),
    },
  },

  build: {
    target: 'es2022',
    outDir: resolve(__dirname, 'app-build'),
    emptyOutDir: true,
    sourcemap: true,
    lib: {
      entry: resolve(__dirname, 'app-path.ts'),
      formats: ['es'],
      fileName: () => 'app-path.js',
    },
  },
});
