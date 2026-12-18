/*
 * Worker entry for the Tk dialog suite.
 *
 * Runs the same checks as the page, with no DOM available. The runtime
 * glue is linked with ENVIRONMENT=web,worker, so it boots here as a
 * module worker. Results go back to the page, which owns the report
 * endpoint.
 */

import { runTkSuite } from './suite-tk.js';

function createSurface() {
  if (typeof OffscreenCanvas === 'undefined') return undefined;
  return new OffscreenCanvas(800, 600);
}

try {
  const { results, lines } = await runTkSuite({
    canvas: createSurface(),
    prefix: 'worker',
  });
  self.postMessage({ ok: true, results, lines });
} catch (error) {
  const message = String(error && error.stack ? error.stack : error);
  self.postMessage({
    ok: false,
    results: [{ name: 'worker: suite boots', ok: false, detail: message }],
    lines: [`FAIL worker: suite boots -- ${message}`],
  });
}
