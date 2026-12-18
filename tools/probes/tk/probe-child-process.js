/*
 * Application-path probe page.
 *
 * Starts the bundled worker that runs createEmX11 + child_process.spawn,
 * collects its results, and posts the verdict to /__result. Kept apart
 * from probe-tk.js because the app path needs the TypeScript API bundle
 * and cannot run on the page itself.
 */

const lines = [];
const results = [];
const out = document.getElementById('out');
const summary = document.getElementById('summary');
const runButton = document.getElementById('run');

function render() {
  out.textContent = lines.join('\n');
}

function append(line) {
  lines.push(line);
  render();
}

function runWorker() {
  const worker = new Worker(new URL('./app-build/app-path.js', import.meta.url), { type: 'module' });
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
          name: 'child_process: suite boots',
          ok: false,
          detail: event.message || 'worker failed to start',
        }],
        lines: [`FAIL child_process: suite boots -- ${event.message || 'worker failed to start'}`],
      });
    };
  });
}

async function post(ok, label) {
  await fetch('/__result', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ ok, lines, summary: label }),
  });
}

async function main() {
  const run = await runWorker();
  for (const line of run.lines) append(line);
  results.push(...run.results);

  const failed = results.filter((item) => !item.ok).length;
  const ok = failed === 0 && results.length > 0;
  const label = `${results.length - failed}/${results.length} checks passed`;
  summary.textContent = ok ? `${results.length} checks passed` : `${failed} of ${results.length} failed`;
  summary.className = ok ? 'pass' : 'fail';
  await post(ok, label);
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
    await post(false, `${results.length - failed}/${results.length} checks passed`);
  }
}

runButton.addEventListener('click', () => {
  lines.length = 0;
  results.length = 0;
  render();
  start();
});

start();
