/*
 * Host sleep for the side-module probe.
 *
 * A side module cannot import the wakeable sleep the main-module build
 * carries, so wait_core.c calls emscripten_sleep there and its wake path
 * resolves whatever the host registered in globalThis.emX11WakeWaiters.
 * This library is that host: it publishes each sleep's resolver, so a
 * probe_push_event from wasm ends the sleep on the same turn instead of
 * waiting out the interval. A negative interval is the event-only
 * sentinel from wait_core.h: the sleep has no timer and only the wake
 * resolves it.
 */

addToLibrary({
  emscripten_sleep__deps: [],
  emscripten_sleep__async: 'auto',
  emscripten_sleep: (ms) => new Promise((resolve) => {
    const waiters =
      globalThis['emX11WakeWaiters'] || (globalThis['emX11WakeWaiters'] = []);
    let entry = null;
    function drop() {
      const at = waiters.indexOf(entry);
      if (at >= 0) waiters.splice(at, 1);
    }
    const timer = ms >= 0 ? setTimeout(() => {
      drop();
      resolve();
    }, ms) : null;
    entry = () => {
      if (timer !== null) clearTimeout(timer);
      drop();
      resolve();
    };
    waiters.push(entry);
  }),
});
