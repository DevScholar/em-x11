/*
 * Worker half of the wait probe. Runs both builds without touching the
 * DOM, which is the environment a Tk dialog actually lives in.
 *
 * The page drives the button presses it needs through messages, so the
 * click still originates on the main thread.
 */

import { runSchedulerSuite, runSuite, summarize } from './driver.js';

async function loadFactory(name) {
  const module = await import(`./${name}.js`);
  return module.default;
}

async function runBuild(name, expectSync) {
  const factory = await loadFactory(name);
  self.postMessage({ type: 'progress', message: `loaded ${name}` });
  const module = await factory({
    print: () => {},
    printErr: () => {},
  });
  self.postMessage({ type: 'progress', message: `started ${name}` });
  const results = await runSuite(module, {
    expectSync,
    push: () => module.ccall('probe_push_event', null, [], []),
    closeDialog: () => module.ccall('probe_dialog_close', null, [], []),
    onStep: (stepName) =>
      self.postMessage({ type: 'progress', message: `${name} ${stepName}` }),
  });
  const summary = summarize(results);
  return { name, ...summary };
}

self.addEventListener('error', (event) => {
  self.postMessage({ type: 'error', message: 'worker error: ' + event.message });
});
self.addEventListener('unhandledrejection', (event) => {
  self.postMessage({
    type: 'error',
    message: 'worker rejection: ' + String(event.reason?.stack || event.reason),
  });
});

self.onmessage = async (event) => {
  if (event.data?.type !== 'run') return;
  try {
    const jspi = await runBuild('probe-jspi', true);
    const asyncBuild = await runBuild('probe-async', false);
    const scheduler = {
      name: 'scheduler',
      ...summarize(await runSchedulerSuite()),
    };
    self.postMessage({ type: 'done', suites: [jspi, asyncBuild, scheduler] });
  } catch (error) {
    self.postMessage({ type: 'error', message: String(error?.stack || error) });
  }
};
