/*
 * Worker half of the wait probe. Runs both builds without touching the
 * DOM, which is the environment a Tk dialog actually lives in.
 *
 * The page drives the button presses it needs through messages, so the
 * click still originates on the main thread.
 */

import {
  runLibraryPollLossySuite,
  runLibraryPollSuite,
  runSchedulerSuite,
  runSideModuleSuite,
  runSuite,
  runTclPollSuite,
  summarize,
} from './driver.js';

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
  const suites = [{ name, ...summarize(results) }];
  if (name === 'probe-jspi') {
    suites.push({
      name: 'tcl-poll',
      ...summarize(await runTclPollSuite(module)),
    });
  }
  return suites;
}

async function runLibraryPoll() {
  const factory = await loadFactory('probe-libpoll');
  const module = await factory({ print: () => {}, printErr: () => {} });
  self.postMessage({ type: 'progress', message: 'started probe-libpoll' });
  return {
    name: 'library poll',
    ...summarize(await runLibraryPollSuite(module)),
  };
}

async function runLibraryPollLossy() {
  const factory = await loadFactory('probe-libpoll-lossy');
  const module = await factory({ print: () => {}, printErr: () => {} });
  self.postMessage({ type: 'progress', message: 'started probe-libpoll-lossy' });
  return {
    name: 'library poll lossy',
    ...summarize(await runLibraryPollLossySuite(module)),
  };
}

async function runSide() {
  const factory = await loadFactory('probe-side');
  const module = await factory({ print: () => {}, printErr: () => {} });
  const results = await runSideModuleSuite(module, {
    push: () => module.ccall('probe_push_event', null, [], []),
  });
  return { name: 'side-module', ...summarize(results) };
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
    const libraryPoll = await runLibraryPoll();
    const libraryPollLossy = await runLibraryPollLossy();
    const side = await runSide();
    const scheduler = {
      name: 'scheduler',
      ...summarize(await runSchedulerSuite()),
    };
    self.postMessage({
      type: 'done',
      suites: [...jspi, ...asyncBuild, libraryPoll, libraryPollLossy, side, scheduler],
    });
  } catch (error) {
    self.postMessage({ type: 'error', message: String(error?.stack || error) });
  }
};
