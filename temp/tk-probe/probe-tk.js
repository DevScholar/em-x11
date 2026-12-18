/*
 * Page entry for the Tk dialog probe.
 *
 * Runs the suite once on the page and once inside a module Worker, then
 * submits both sets of results. The Worker run is the one that matches
 * how tcldide actually hosts Tk, and it is where a DOM-only pump would
 * quietly stop working.
 */

import { runTkSuite } from './suite-tk.js';

const lines = [];
const results = [];
const out = document.getElementById('out');
const summary = document.getElementById('summary');
const canvas = document.getElementById('screen');
const runButton = document.getElementById('run');

function render() {
  out.textContent = lines.join('\n');
}

function append(line) {
  lines.push(line);
  render();
}

function runWorkerSuite() {
  const worker = new Worker(new URL('./probe-tk-worker.js', import.meta.url), { type: 'module' });
  return new Promise((resolve) => {
    const done = (payload) => {
      worker.terminate();
      resolve(payload);
    };
    worker.onmessage = (event) => done(event.data);
    worker.onerror = (event) => {
      event.preventDefault();
      done({
        ok: false,
        results: [{
          name: 'worker: suite boots',
          ok: false,
          detail: event.message || 'worker failed to start',
        }],
        lines: [`FAIL worker: suite boots -- ${event.message || 'worker failed to start'}`],
      });
    };
  });
}

async function main() {
  const pageRun = await runTkSuite({
    canvas,
    prefix: 'page',
    onLine: append,
  });
  results.push(...pageRun.results);

  append('-- worker run --');
  const workerRun = await runWorkerSuite();
  for (const line of workerRun.lines) append(line);
  results.push(...workerRun.results);

  const failed = results.filter((item) => !item.ok).length;
  const ok = failed === 0 && results.length > 0;
  summary.textContent = ok
    ? `${results.length} checks passed`
    : `${failed} of ${results.length} failed`;
  summary.className = ok ? 'pass' : 'fail';

  await fetch('/__result', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({
      ok,
      lines,
      summary: `${results.length - failed}/${results.length} checks passed`,
    }),
  });
}

async function start() {
  runButton.disabled = true;
  try {
    await main();
  } catch (error) {
    const detail = String(error && error.stack ? error.stack : error);
    append(`FAIL probe completed -- ${detail}`);
    results.push({ name: 'probe completed', ok: false, detail });
    const failed = results.filter((item) => !item.ok).length;
    summary.textContent = `${failed} of ${results.length} failed`;
    summary.className = 'fail';
    await fetch('/__result', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({
        ok: false,
        lines,
        summary: `${results.length - failed}/${results.length} checks passed`,
      }),
    });
  }
}

runButton.addEventListener('click', () => {
  lines.length = 0;
  results.length = 0;
  render();
  start();
});

start();
