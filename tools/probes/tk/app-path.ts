/*
 * Application-path worker entry.
 *
 * This is the path tcldide actually uses. launch-tk.ts calls
 * createEmX11({canvas}) and then emX11.child_process.spawn(glueURL).
 * The Host comes from createEmX11 and is handed to the wasm through
 * Module.emX11Host, so the default Host pre-js stays out of it. The
 * suite gets the resulting Module through its `boot` override and runs
 * the same ten checks against it.
 *
 * The worker owns the OffscreenCanvas, which matches how the app is
 * deployed. Input is injected through the same C bridges the host uses
 * on the main thread, so a stolen or dropped event still shows up.
 */

import { createEmX11 } from '../../../src/index.js';
import { runTkSuite } from './suite-tk.js';

const RUNTIME_DIR = '/apps/tcldide/build/artifacts/tcldide-runtime-tk';
const GLUE_URL = `${RUNTIME_DIR}/tcldide-runtime-tk.js`;
const WASM_URL = `${RUNTIME_DIR}/tcldide-runtime-tk.wasm`;

const WIDTH = 800;
const HEIGHT = 600;

const lines: string[] = [];
const log = (line: string): void => {
  lines.push(line);
};

async function main(): Promise<void> {
  const surface = new OffscreenCanvas(WIDTH, HEIGHT);

  const emX11 = await createEmX11({
    /* createEmX11 types the option as HTMLCanvasElement. The Host reads
     * an OffscreenCanvas through the same branch at runtime. */
    canvas: surface as unknown as HTMLCanvasElement,
    width: WIDTH,
    height: HEIGHT,
    stdout: (line) => log(`[stdout] ${line}`),
    stderr: (line) => log(`[stderr] ${line}`),
    loaderCache: 'bypass',
  });

  const childProcess = emX11.child_process.spawn(GLUE_URL, { wasmUrl: WASM_URL });
  await childProcess.ready;
  const Module = await childProcess.module;

  log(`spawned pid=${childProcess.pid} program=${childProcess.thisProgram}`);

  const { results } = await runTkSuite({
    prefix: 'child_process',
    boot: async () => ({ Module }),
    onLine: log,
  });

  self.postMessage({
    ok: results.every((item) => item.ok) && results.length > 0,
    results,
    lines,
  });
}

main().catch((error) => {
  const message = String(error && error.stack ? error.stack : error);
  self.postMessage({
    ok: false,
    results: [{ name: 'child_process: suite boots', ok: false, detail: message }],
    lines: [...lines, `FAIL child_process: suite boots -- ${message}`],
  });
});
