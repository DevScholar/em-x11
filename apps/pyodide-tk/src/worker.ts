/**
 * pyodide-tk worker.
 *
 * Runs Pyodide + Tcl/Tk + em-x11 host entirely off the main thread.
 * The main thread transfers an OffscreenCanvas via the 'init' message
 * and forwards mouse/keyboard events as plain data; this worker owns
 * everything else (Pyodide load, asset staging, side-module dlopen,
 * Tk widget tree, RAF-equivalent pump).
 *
 * Why a worker: the Tcl event loop must be driven by JS calling
 * `_bootstrap_app.dooneevent()` repeatedly (so the GIL is released
 * around each Tcl_DoOneEvent and Python callbacks like button -command
 * can re-enter the interpreter). On the main thread, a tight pump
 * starves the rendering pipeline -- gray square takes 14s, widgets
 * never finish their map chain. In a worker the JS pump runs on its
 * own thread; the main thread is free to schedule paints and route
 * input.
 */

import { createEmX11, type EmX11 } from '@emX11/index.js';
import { makeSideModuleSurface } from '@emX11/host/connection.js';
import type {
  WorkerInboundMessage,
  WorkerOutboundMessage,
  MouseRelay,
  KeyRelay,
  WheelRelay,
  TextKeyRelay,
} from './worker-protocol.js';

const ctx: DedicatedWorkerGlobalScope = self as unknown as DedicatedWorkerGlobalScope;

/* Wake table for the side module's wait core. em_x11_wait_wake() runs
 * em_x11_js_wait_wake(), which resolves every entry here, so a sleep
 * registered below ends on the producer signal instead of its timeout.
 * The host declares the table to the wait core through
 * em_x11_poll_set_host_wakeable(), which is what lets an endless wait
 * back off instead of waking every 5 ms. */
type WakeEntry = (woken: number) => void;
const wakeWaiters: WakeEntry[] = [];
(globalThis as Record<string, unknown>).emX11WakeWaiters = wakeWaiters;

function waitInterval(ms: number): Promise<void> {
  return new Promise((resolve) => {
    let entry: WakeEntry | null = null;
    const drop = (): void => {
      if (!entry) return;
      const at = wakeWaiters.indexOf(entry);
      if (at >= 0) wakeWaiters.splice(at, 1);
      entry = null;
    };
    /* A negative interval is the wait core's event-only sentinel: the
     * suspension has no timer and only a producer wake resolves it. */
    const timer =
      ms >= 0
        ? setTimeout(() => {
            drop();
            resolve();
          }, ms)
        : null;
    entry = () => {
      if (timer !== null) clearTimeout(timer);
      drop();
      resolve();
    };
    wakeWaiters.push(entry);
  });
}
(globalThis as Record<string, unknown>).__emX11WaitInterval = waitInterval;

function post(msg: WorkerOutboundMessage, transfer?: Transferable[]): void {
  if (transfer && transfer.length) ctx.postMessage(msg, transfer);
  else ctx.postMessage(msg);
}

function logToMain(line: string): void {
  post({ type: 'log', line });
}

let emX11: EmX11 | null = null;
let booted = false;

/* Poll byte loss counters of libem_x11_libc_override. Bound once the
 * module loads; the sample counter lets the page distinguish a fresh
 * reading from a repeated one. */
interface PollLossCounters {
  bytes: number;
  micros: number;
  maxMicros: number;
}
let readPollLoss: (() => PollLossCounters) | null = null;
let resetPollLoss: (() => void) | null = null;
let pollLossSamples = 0;

function reportPollLoss(reset: boolean): void {
  let counters: PollLossCounters = { bytes: 0, micros: 0, maxMicros: 0 };
  if (reset && resetPollLoss) resetPollLoss();
  if (readPollLoss) counters = readPollLoss();
  pollLossSamples += 1;
  post({
    type: 'pollLoss',
    bytes: counters.bytes,
    micros: counters.micros,
    maxMicros: counters.maxMicros,
    sample: pollLossSamples,
    reset,
  });
}

/** Track the XIM-focused window so preedit messages (which carry no window
 *  field) can be routed to the correct InputBridge module. Updated by the
 *  textInputRemote.setFocus/clearFocus closures below. */
let imeFocusedWindow: number | null = null;

ctx.addEventListener('message', (ev: MessageEvent<WorkerInboundMessage>) => {
  const msg = ev.data;
  switch (msg.type) {
    case 'init':
      if (booted) return;
      booted = true;
      void boot(msg.surface, msg.width, msg.height, msg.demoCode).catch((err) => {
        post({ type: 'error', message: String(err?.stack ?? err) });
      });
      break;
    case 'mousedown':
    case 'mouseup':
    case 'mousemove':
      onMouse(msg);
      break;
    case 'keydown':
    case 'keyup':
      onKey(msg);
      break;
    case 'wheel':
      onWheel(msg);
      break;
    case 'textKey':
      onTextKey(msg);
      break;
    case 'clipboardStage':
      onClipboardStage(msg.bytes);
      break;
    case 'imePreeditStart':
      if (emX11 && imeFocusedWindow !== null)
        emX11._host.devices.pushPreeditStart(imeFocusedWindow);
      break;
    case 'imePreeditDraw':
      if (emX11 && imeFocusedWindow !== null && msg.text) {
        emX11._host.devices.pushPreeditDraw(
          imeFocusedWindow, msg.text, msg.caret, msg.chgFirst, msg.chgLength);
      }
      break;
    case 'imePreeditDone':
      if (emX11 && imeFocusedWindow !== null)
        emX11._host.devices.pushPreeditDone(imeFocusedWindow);
      break;
    case 'pollLossSample':
      reportPollLoss(false);
      break;
    case 'pollLossReset':
      reportPollLoss(true);
      break;
  }
});

function onMouse(m: MouseRelay): void {
  if (!emX11) return;
  if (m.type === 'mousedown') {
    emX11.display.inject.mouseDown({ x: m.x, y: m.y, button: m.button, modifiers: m.modifiers });
  } else if (m.type === 'mouseup') {
    emX11.display.inject.mouseUp({ x: m.x, y: m.y, button: m.button, modifiers: m.modifiers });
  } else {
    emX11.display.inject.mouseMove({ x: m.x, y: m.y, modifiers: m.modifiers });
  }
  wakePump();
}

function onKey(k: KeyRelay): void {
  if (!emX11) return;
  if (k.type === 'keydown') {
    emX11.display.inject.keyDown({ keysym: k.keysym, keycode: k.keycode, modifiers: k.modifiers, hasFocus: k.hasFocus, text: k.text });
  } else {
    emX11.display.inject.keyUp({ keysym: k.keysym, keycode: k.keycode, modifiers: k.modifiers, hasFocus: k.hasFocus, text: k.text });
  }
  wakePump();
}

function onWheel(w: WheelRelay): void {
  if (!emX11) return;
  emX11.display.inject.wheel({ x: w.x, y: w.y, deltaY: w.deltaY, modifiers: w.modifiers });
  wakePump();
}

function onTextKey(t: TextKeyRelay): void {
  if (!emX11 || !t.text) return;
  emX11.display.inject.textKey(t.text);
  wakePump();
}

/** main → worker: clipboard bytes pre-fetched ahead of a paste action.
 *  libem_x11's em_x11_js_clipboard_read_begin reads
 *  globalThis.__emX11ClipboardBytes synchronously from this realm; the
 *  main thread can't touch the worker's globalThis so it has to relay
 *  via postMessage. */
function onClipboardStage(bytes: Uint8Array): void {
  /* Defensive copy: the Uint8Array we receive may be backed by a
   * transferred buffer; libem_x11 wants to mutate / null-out the cache
   * via _fetch, and the buffer must outlive the postMessage frame. */
  (globalThis as { __emX11ClipboardBytes?: Uint8Array | null }).__emX11ClipboardBytes =
    bytes && bytes.byteLength > 0 ? new Uint8Array(bytes) : null;
}

/* The pump's adaptive scheduler is installed by boot() once `drain` is
 * available. Until then wakePump is a no-op: input messages that arrive
 * before the user code finished loading just queue events in em-x11; the
 * post-settle pump kickoff drains them. */
let wakePump: () => void = () => {};

/* -------------------------------------------------------------------------
 * Pyodide private-API surface
 *
 * Pyodide does not yet expose `loadDynlib`, the in-memory exports table
 * (`_module.LDSO.loadedLibsByName`), or memory marshalling helpers
 * (`_malloc`/`stringToUTF8`) on its public surface. We need all three to
 * stand up libem_x11/_tkinter and to bind libem_x11's exports as the
 * em-x11 default module before _tkinter loads.
 *
 * Concentrating the casts here keeps the rest of boot() typed against
 * named local types -- when Pyodide adds public APIs (or renames the
 * internal slots in a minor release), this is the only block that needs
 * to move.
 * ------------------------------------------------------------------------- */

interface DynlibLoader {
  loadDynlib(path: string, opts: { global?: boolean; allowUndefined?: boolean }): Promise<void>;
}
interface PyMemorySurface {
  _malloc(size: number): number;
  _free(ptr: number): void;
  stringToUTF8(str: string, ptr: number, max: number): void;
  lengthBytesUTF8(str: string): number;
  LDSO: {
    loadedLibsByName: Record<string, { exports?: Record<string, unknown> } | undefined>;
  };
}
interface PyodideInternals {
  loadDynlib(path: string, opts?: { global?: boolean; allowUndefined?: boolean }): Promise<void>;
  loadedLibExports(path: string): Record<string, unknown> | undefined;
  memorySurface(): PyMemorySurface;
}

function pyodideInternals(py: unknown): PyodideInternals {
  const anyPy = py as { _api: DynlibLoader; _module: PyMemorySurface };
  return {
    loadDynlib(path, opts = {}) {
      return anyPy._api.loadDynlib(path, { allowUndefined: true, ...opts });
    },
    loadedLibExports(path) {
      return anyPy._module.LDSO.loadedLibsByName[path]?.exports;
    },
    memorySurface() {
      return anyPy._module;
    },
  };
}

async function boot(
  surface: OffscreenCanvas,
  width: number,
  height: number,
  demoCode: string,
): Promise<void> {
  /* --- Stage: parallel asset prefetch + pyodide.mjs import ---
   *
   * All pyodide-tk assets are bundled into two tarballs during staging
   * (see scripts/stage-assets.sh):
   *   libs.tar   — .so side modules + tcl8.6/ + tk8.6/ (extract to /usr/lib)
   *   python.tar — _tkinter.so + turtle.py + tkinter/ (extract to site-packages)
   *
   * Two fetches instead of 14+ eliminates HTTP/1.1 connection queueing.
   * They start alongside the pyodide.mjs import so the browser can
   * download everything concurrently with Pyodide's own pyodide.asm.wasm
   * (~9 MB) + python_stdlib.zip.
   */
  const fetchAB = (url: string): Promise<ArrayBuffer> =>
    fetch(url).then((r) => {
      if (!r.ok) throw new Error(`fetch ${url}: ${r.status}`);
      return r.arrayBuffer();
    });
  const A = '/pyodide-tk-assets';
  const pyodideUrl = new URL('/pyodide/pyodide.mjs', ctx.location.origin).href;
  const indexURL = new URL('/pyodide/', ctx.location.origin).href;
  const pending = {
    pyodide:  import(/* @vite-ignore */ pyodideUrl),
    libsTar:  fetchAB(`${A}/libs.tar`),
    pythonTar:fetchAB(`${A}/python.tar`),
  };

  /* --- Stage: load Pyodide ---
   *
   * In a worker we still resolve URLs against the page origin (same as
   * main-thread path). importScripts is gone in type=module workers;
   * use dynamic import.
   */
  const { loadPyodide } = await pending.pyodide;

  const py = await loadPyodide({
    indexURL,
    env: {
      TCL_LIBRARY: '/usr/lib/tcl8.6',
      TK_LIBRARY: '/usr/lib/tk8.6',
      DISPLAY: ':0',
      HOME: '/home/pyodide',
    },
    /* Surface Python stderr (and traceback output) to main so it lands in
     * the harness log instead of the worker's hidden console. We don't
     * redirect stdout -- demo print() noise stays in DevTools. */
    stderr: (line: string) => logToMain(line),
  });

  /* Register the canvas through Pyodide's official canvas API so
   * SDL-based packages and user code that check pyodide.canvas or
   * Module.canvas find it. We pass the same surface directly to
   * createEmX11 so em-x11 paints into Pyodide's single source of truth. */
  (surface as unknown as Record<string,unknown>).id = 'canvas';
  py.canvas.setCanvas2D(surface as unknown as HTMLCanvasElement);

  /* --- Stage: em-x11 host (must precede libX11.so dlopen) ---
   *
   * The EM_JS bridges in libX11 read Module['emX11Host'] synchronously
   * from each X call; createEmX11/connection.open sets this slot.
   *
   * textInputRemote: forward XSetICFocus / Tk_SetCaretPos commands
   * to main, which owns the hidden <textarea> the OS IME anchors to.
   * Without this the worker's TextInputOverlay no-ops (no DOM in a
   * worker realm) and the OS IME has no anchor element -- shift can't
   * flip Chinese/English, no candidate window appears.
   */
  emX11 = await createEmX11({
    canvas: surface,
    width,
    height,
    textInputRemote: {
      setFocus: (window) => {
        imeFocusedWindow = window;
        post({ type: 'imeFocus', window });
      },
      clearFocus: () => {
        imeFocusedWindow = null;
        post({ type: 'imeClearFocus' });
      },
      setSpot: (window, spotX, spotY) =>
        post({ type: 'imeSpot', window, spotX, spotY }),
      positionHint: (absX, absY) =>
        post({ type: 'imePositionHint', absX, absY }),
      /* Preedit methods exist for interface completeness: in worker mode
       * preedit events flow main→worker through createDomTextInputBridge
       * callbacks, not through this remote. These are no-ops. */
      preeditStart: () => {},
      preeditDraw: () => {},
      preeditDone: () => {},
    },
  });

  /* Tk wrote to CLIPBOARD: libem_x11's em_x11_js_clipboard_write_utf8
   * reads Module['emX11Host'].clipboardWriteRemote. Worker realm has
   * no reliable navigator.clipboard.writeText (no user activation
   * across the thread boundary), so we post the bytes back to main
   * where the DOM holds the permission. Install the hook on the
   * Host object that the bridge already reads. */
  (emX11._host as unknown as Record<string, unknown>).clipboardWriteRemote =
    (bytes: Uint8Array): void => {
      const snapshot = new Uint8Array(bytes);
      post({ type: 'clipboardWrite', bytes: snapshot });
    };

  /* Cursor bridge: em-x11's InputBridge.applyCursorFor() normally
   * writes el.style.cursor on the canvas DOM element. In a worker
   * (OffscreenCanvas) that path bails out. Install a remote so the
   * resolved CSS cursor is posted to main, which owns the visible
   * <canvas> and applies it there. Sent on XDefineCursor / CWCursor
   * changes and on every mouse move. */
  emX11._host.devices.setCursorRemote((css: string) => {
    post({ type: 'cursorChange', css });
  });

  /* libem_x11_libc_override.so provides strong poll/select overrides
   * (loaded {global:true} below). Tcl's default Unix notifier calls
   * select() which reaches our overridden poll(), which checks fd
   * readiness and yields via emscripten_sleep for blocking waits.
   * DONT_WAIT (timeout=0) returns immediately — no sleep, no JSPI unwind.
   *
   * wakePump stays a no-op: input messages that arrive before drain is
   * bound are harmless.  After boot, X events are picked up by the
   * Python mainloop's DONT_WAIT polling loop. */
  let drainRef: ((max: number) => number) | null = null;

  const pyi = pyodideInternals(py);

  /* --- Stage: unpack bundled tarballs into MEMFS ---
   *
   * libs.tar → /usr/lib/       (.so files + tcl8.6/ + tk8.6/)
   * python.tar → /lib/python3.14/site-packages/  (_tkinter.so + turtle.py + tkinter/)
   *
   * py.unpackArchive extracts in C, ~30x faster than per-file FS.writeFile.
   */
  py.FS.mkdirTree('/usr/lib');
  py.FS.mkdirTree('/lib/python3.14/site-packages');
  const [libsTarBuf, pythonTarBuf] = await Promise.all([pending.libsTar, pending.pythonTar]);
  py.unpackArchive(libsTarBuf,   'tar', { extractDir: '/usr/lib' });
  py.unpackArchive(pythonTarBuf, 'tar', { extractDir: '/lib/python3.14/site-packages' });

  /* --- Stage: load em-x11 split side modules ---
   *
   * Load order: libX11.so first because libem_x11_libc_override.so NEEDEDs
   * the push functions (em_x11_push_*).  libX11.so in turn NEEDEDs
   * libem_x11_libc_override.so (em_x11_libc_override_push), so loading
   * libX11.so first triggers a recursive dlopen that resolves both.
   *
   * emscripten_sleep is injected into wasmImports because
   * libem_x11_libc_override.so imports it (poll() blocking path).
   */
  const wasmImports = pyi.memorySurface().LDSO.loadedLibsByName['__main__']?.exports;
  if (wasmImports) {
    wasmImports['emscripten_sleep'] = (ms: number) => {
      return new Promise((resolve) => setTimeout(resolve, ms));
    };
    /* em_x11_drain_sab was the old SharedArrayBuffer-based ring-drain
     * function from the pre-JSPI channel/worker mode (removed 2026-05-07).
     * If a stale side module still imports it, provide a no-op stub so
     * Pyodide's dynamic linker doesn't fail. The symbol is never called
     * in the current DONT_WAIT polling path. */
    wasmImports['em_x11_drain_sab'] = () => {
      console.warn('[pyodide-tk] em_x11_drain_sab called unexpectedly — stale side module?');
    };
  }
  await pyi.loadDynlib('/usr/lib/libX11.so', { global: true });
  await pyi.loadDynlib('/usr/lib/libem_x11_libc_override.so', { global: true });

  /* The side module states EM_X11_POLL_ALLOW_BYTE_LOSS, so poll()'s
   * readiness fallback drops a byte and counts it. Bind those exports
   * here so the harness can show the counters in the page and clear
   * them on demand. */
  const libcExports = pyi.loadedLibExports('/usr/lib/libem_x11_libc_override.so');
  const lossBytes = libcExports?.em_x11_poll_loss_bytes;
  const lossMicros = libcExports?.em_x11_poll_loss_micros;
  const lossMaxMicros = libcExports?.em_x11_poll_loss_max_micros;
  const lossReset = libcExports?.em_x11_poll_loss_reset;
  if (typeof lossBytes === 'function' && typeof lossMicros === 'function' &&
      typeof lossMaxMicros === 'function' && typeof lossReset === 'function') {
    readPollLoss = () => ({
      bytes: Number((lossBytes as () => number)()),
      micros: Number((lossMicros as () => number)()),
      maxMicros: Number((lossMaxMicros as () => number)()),
    });
    resetPollLoss = () => (lossReset as () => void)();
  } else {
    logToMain('poll loss: libem_x11_libc_override.so has no loss counters');
  }

  await pyi.loadDynlib('/usr/lib/libtcl8.6.so', { global: true });
  await pyi.loadDynlib('/usr/lib/libXft.so', { global: true });

  /* Pre-bind libX11's exports as the default module for ANY future
   * XOpenDisplay. Doing this BEFORE _tkinter loads means tkinter.Tk()'s
   * very first XOpenDisplay picks up the surface automatically -- we
   * don't need a manual `_tkinter.create` bootstrap call (which would
   * create a second redundant Tk root that ends up obscuring the real
   * widgets).
   */
  const libX11Exports = pyi.loadedLibExports('/usr/lib/libX11.so');
  const moduleSurface = makeSideModuleSurface(
    libX11Exports as Record<string, (...args: unknown[]) => unknown>,
    pyi.memorySurface(),
  );
  emX11._host.connection.setDefaultModule(moduleSurface);

  await pyi.loadDynlib('/lib/python3.14/site-packages/_tkinter.so', { global: false });

  /* libtcldide: ::tcldide::dom and ::tcldide::jscall Tcl commands. Loaded
   * globally so its Tcldide_Init export is reachable via ctypes.CDLL.
   * Optional — if the .so wasn't built (sibling tcldide missing from
   * libs.tar), the prelude below catches the CDLL failure and no-ops. */
  try {
    await pyi.loadDynlib('/usr/lib/libtcldide.so', { global: true });
  } catch {
    // libtcldide not built — ::tcldide::dom / ::tcldide::jscall unavailable
  }

  /* --- Stage: worker-side Python prelude ---
   *
   * Patch -- tkinter.Misc.after(ms) sync sleep:
   * The no-callback variant of Misc.after lowers to Tcl's sync
   * `after delay`, which busy-loops Tcl_DoOneEvent(DONT_WAIT) until
   * the wall clock elapses — no JS yield, ~7s of CPU with nothing
   * painted.  Route the sync-sleep branch through
   * pyodide.ffi.run_sync(asyncio.sleep(...)) which suspends via JSPI.
   * Misc.after-with-callback paths fall through unchanged.
   *
   * Patch -- Misc.mainloop / tkinter.mainloop / Misc.quit:
   * Standard desktop tkinter / turtle / PySimpleGUI code assumes
   * `root.mainloop()` **blocks** until a callback invokes `root.quit()`.
   *
   * The mainloop pumps in a two-level loop:
   *   Inner: drain all queued events via dooneevent(2) (DONT_WAIT).
   *          Loop until the queue is empty or 256 cap, to avoid the
   *          one-event-per-frame stall that stretches widget realize/
   *          map/expose to seconds.
   *   Outer: yield to the browser event loop via
   *          run_sync(asyncio.sleep(0.005)) so rAF fires, input
   *          arrives, and the page stays responsive.  5ms matches
   *          typical rAF intervals; idle CPU is near zero.
   *
   * Quit detection is a Python-level counter bumped by a monkey-patched
   * `Misc.quit`; nested mainloops work because each level snapshots the
   * counter on entry and exits when it bumps.
   *
   * Note: we deliberately do NOT patch Misc.update / Misc.update_idletasks
   * to yield. Those are "flush pending events" not "show now" -- the
   * next yield (a Misc.after sleep, or mainloop's batch yield) will
   * composite the post-update state. Yielding inside update() makes
   * turtle's _Screen.setup() show its default-sized scroll area for
   * a frame before the geometry resize lands.
   */
  await py.runPythonAsync(`
import tkinter, asyncio, js, ctypes
import tkinter.messagebox as _em_x11_messagebox
from pyodide.ffi import run_sync, create_once_callable

# Emscripten has no LANG/LC_ALL; Tcl defaults to iso8859-1.
# Pin system encoding to utf-8 so msgcat-sourced .msg files
# (zh_cn.msg etc.) decode correctly.
tkinter.Tcl().eval('encoding system utf-8')

# tcldide bridge: ::tcldide::dom and ::tcldide::jscall Tcl commands. The .so is
# loaded globally above; bind Tcldide_Init via ctypes and call it on every
# Tk root immediately after construction so examples can use the commands
# without any setup boilerplate. If libtcldide wasn't shipped (sibling
# tcldide not built), the CDLL load fails and we leave Tk.__init__
# alone -- standard tkinter still works, ::tcldide::* just isn't there.
try:
    _tcldide = ctypes.CDLL('/usr/lib/libtcldide.so')
    _tcldide.Tcldide_Init.argtypes = [ctypes.c_void_p]
    _tcldide.Tcldide_Init.restype  = ctypes.c_int
    _tcldide_orig_tk_init = tkinter.Tk.__init__
    def _tcldide_install_on_tk(self, *a, **kw):
        _tcldide_orig_tk_init(self, *a, **kw)
        try:
            _tcldide.Tcldide_Init(self.tk.interpaddr())
        except Exception as e:
            import sys
            print('tcldide: Tcldide_Init failed:', e, file=sys.stderr)
    tkinter.Tk.__init__ = _tcldide_install_on_tk
except OSError:
    pass

# Load em_x11_is_blocking_in_poll for outer-pump gating.
# When an inner event loop (tkwait/vwait) is blocked in poll() ->
# emscripten_sleep(), g_in_blocking_poll == 1.  The outer pump MUST skip
# dooneevent(DONT_WAIT) during this window to avoid stealing events
# from the inner loop's ring buffer.
try:
    _em_x11_eq = ctypes.CDLL('/usr/lib/libem_x11_libc_override.so')
    _em_x11_eq.em_x11_is_blocking_in_poll.restype = ctypes.c_int
except OSError:
    _em_x11_eq = None

# emscripten_sleep() from side modules does NOT suspend JSPI fibers in
# Emscripten 5.0.3 — the JSPI wrappers are only applied to the main module.
# Register a ctypes callback that uses the main module's JSPI-capable
# asyncio.sleep() to yield from the blocking poll path. The wait itself
# goes through the host's wake table, so em_x11_wait_wake() ends it on
# the turn a producer signals instead of waiting out the interval.
try:
    _poll_yield_cb_type = ctypes.CFUNCTYPE(None, ctypes.c_int)
    _poll_yield_cb = _poll_yield_cb_type(
        lambda ms: run_sync(js.__emX11WaitInterval(ms)))
    _em_x11_eq.em_x11_poll_set_yield_fn(_poll_yield_cb)
    _em_x11_eq.em_x11_poll_set_host_wakeable(1)
except Exception as e:
    import sys
    print('poll_yield: failed to register yield callback:', e, file=sys.stderr)

async def _em_x11_yield_frame():
    fut = asyncio.get_event_loop().create_future()
    # create_once_callable: keep the Python callback alive until JS
    # actually fires it. A bare lambda would be a borrowed proxy that
    # Pyodide auto-destroys when js.setTimeout returns.
    js.setTimeout(create_once_callable(lambda: fut.set_result(None)), 0)
    await fut

_em_x11_orig_after = tkinter.Misc.after
def _em_x11_yielding_after(self, ms, func=None, *args):
    if func is None:
        run_sync(asyncio.sleep(ms / 1000))
        return None
    return _em_x11_orig_after(self, ms, func, *args)
tkinter.Misc.after = _em_x11_yielding_after

# Quit accounting. Stock tkinter.Misc.quit calls into Tcl-side
# Tkapp_Quit, which sets a static flag inside _tkinter.c that the
# bundled Tkapp_MainLoop reads. We don't run that mainloop, so we mirror
# the flag in pure Python: every quit() bumps the counter, our mainloop
# snapshots it on entry and exits when it bumps. Counter (not bool)
# preserves nested-mainloop semantics: a modal dialog calling mainloop
# inside an outer mainloop pops exactly one level per quit.
_em_x11_quit_count = [0]
_em_x11_orig_quit = tkinter.Misc.quit
def _em_x11_quit(self):
    _em_x11_quit_count[0] += 1
    try:
        _em_x11_orig_quit(self)
    except Exception:
        # On a destroyed interpreter the Tcl call can raise; the Python
        # counter is what our mainloop reads, so the bump is what matters.
        pass
tkinter.Misc.quit = _em_x11_quit

# Deferred command callbacks.
#
# A dialog cannot open from inside a Tcl dispatch: tkwait reaches the
# side module poll(), and JSPI refuses to suspend across the JS
# trampolines between the side modules and Pyodide, so the page dies
# with SuspendError. Running the same callback one pump tick later, on a
# wasm stack that holds only main module frames, removes those frames
# and lets a modal dialog yield while it is open.
#
# Only callbacks without substitution are deferred: -command and after
# handlers ignore their return value, while validation and binding
# callbacks (which pass a substitution string) still have to answer
# synchronously inside Tcl.
_em_x11_pending = []
_em_x11_in_dispatch = [False]
# Non-zero while a Python callback runs below a Tcl frame. The wait
# core cannot suspend there, so a blocking tkinter wait has to hand its
# loop to the pending runner instead of running it on this stack.
_em_x11_tcl_depth = [0]

def _em_x11_mark_tcl(func):
    def _em_x11_tcl_entry(*args):
        _em_x11_tcl_depth[0] += 1
        try:
            return func(*args)
        finally:
            _em_x11_tcl_depth[0] -= 1
    return _em_x11_tcl_entry

_em_x11_orig_register = tkinter.Misc._register
def _em_x11_register(self, func, subst=None, needcleanup=1):
    if subst is None:
        wrapper = tkinter.CallWrapper(func, None, self)
        def _em_x11_enqueue(*args):
            # Outside Tcl dispatch there is nothing to defer around, and
            # traces and other synchronous callers rely on the callback
            # having run when the Tcl call returns.
            if _em_x11_in_dispatch[0]:
                _em_x11_pending.append((wrapper, args))
            else:
                wrapper(*args)
        return _em_x11_orig_register(
            self, _em_x11_mark_tcl(_em_x11_enqueue), None, needcleanup)
    return _em_x11_orig_register(
        self, _em_x11_mark_tcl(func), subst, needcleanup)
tkinter.Misc._register = _em_x11_register

def _em_x11_pump_events(tkapp, budget=256):
    handled = 0
    _em_x11_in_dispatch[0] = True
    try:
        while handled < budget:
            try:
                if not tkapp.dooneevent(2):
                    break
            except Exception:
                break
            handled += 1
    finally:
        _em_x11_in_dispatch[0] = False
    return handled

def _em_x11_run_pending(limit=64):
    handled = 0
    while _em_x11_pending and handled < limit:
        wrapper, args = _em_x11_pending.pop(0)
        handled += 1
        wrapper(*args)
    return handled

# wait_window: Tk's tkwait window loops inside the Tcl notifier, whose
# poll() reaches the wait core on a stack that still holds the side
# module JS trampolines, so the suspension is refused and Pyodide stops
# with SuspendError. IDLE's About box ends with self.wait_window(), which
# is exactly that call. The message box loop below pumps the same events
# without entering a blocking Tcl wait, and this gives wait_window the
# same shape.
#
# The About box is opened from the <<about-idle>> binding, so the
# request arrives with Tcl frames below the Python stack. Running the
# loop there would hit the same refusal on its first suspension, so the
# loop is queued for the pending runner, which runs it after the
# binding returns, on the top of the Python stack. The dialog stays
# open and modal either way, because the queued loop owns the event
# stream until the window is gone.
def _em_x11_window_alive(window):
    try:
        return bool(window.winfo_exists())
    except tkinter.TclError:
        return False

def _em_x11_wait_window_loop(tkapp, window):
    while _em_x11_window_alive(window):
        _em_x11_pump_events(tkapp)
        _em_x11_run_pending()
        if not _em_x11_window_alive(window):
            return
        run_sync(asyncio.sleep(0.005))

def _em_x11_wait_window(self, window=None):
    if window is None:
        window = self
    if _em_x11_tcl_depth[0] > 0:
        _em_x11_pending.append(
            (lambda: _em_x11_wait_window_loop(self.tk, window), ()))
        return
    _em_x11_wait_window_loop(self.tk, window)
tkinter.Misc.wait_window = _em_x11_wait_window

def _em_x11_misc_mainloop(self, n=0):
    target = _em_x11_quit_count[0]
    tkapp = self.tk
    try:
        while _em_x11_quit_count[0] == target:
            # Drain all pending events without blocking UNLESS an
            # inner event loop (tkwait/vwait) is currently blocked
            # in poll()->emscripten_sleep().  dooneevent(2) =
            # TCL_DONT_WAIT.  Loop until queue is empty to avoid the
            # one-event-per-frame stall that stretches widget
            # realize/map/expose to seconds.
            if (_em_x11_eq is None or
                not _em_x11_eq.em_x11_is_blocking_in_poll()):
                _em_x11_pump_events(tkapp)
            _em_x11_run_pending()
            # Yield to the browser event loop so rAF fires, input
            # arrives, and the page stays responsive.  5ms matches
            # typical rAF intervals and keeps idle CPU near zero.
            run_sync(asyncio.sleep(0.005))
    finally:
        if _em_x11_quit_count[0] > target:
            _em_x11_quit_count[0] -= 1
tkinter.Misc.mainloop = _em_x11_misc_mainloop

def _em_x11_module_mainloop(n=0):
    root = tkinter._default_root
    if root is None:
        return None
    return _em_x11_misc_mainloop(root, n)
tkinter.mainloop = _em_x11_module_mainloop

# Modal message boxes.
#
# Tk's own tk_messageBox blocks in tkwait, whose select() reaches
# libem_x11's poll() inside a side module, and that wait cannot suspend.
# The Python entry points are routed to a Toplevel dialog whose loop
# yields the way the mainloop does. The button set per type and the
# returned names (ok, cancel, yes, no, retry, abort, ignore) match
# tkinter.messagebox, so callers need no change.
_EM_X11_MESSAGEBOX_BUTTONS = {
    'ok': ('ok',),
    'okcancel': ('ok', 'cancel'),
    'retrycancel': ('retry', 'cancel'),
    'yesno': ('yes', 'no'),
    'yesnocancel': ('yes', 'no', 'cancel'),
    'abortretryignore': ('abort', 'retry', 'ignore'),
}

def _em_x11_messagebox_show(title=None, message=None, _icon=None, _type=None, **options):
    parent = options.get('parent') or tkinter._default_root
    if parent is None:
        raise RuntimeError('messagebox: no default root window')
    names = _EM_X11_MESSAGEBOX_BUTTONS.get(_type or 'ok', ('ok',))
    default_name = options.get('default')
    answer = [None]

    dialog = tkinter.Toplevel(parent)
    dialog.title(title if title is not None else 'Message')
    dialog.configure(bg='#ffffff', highlightbackground='#8a8a8a',
                     highlightthickness=1)
    dialog.resizable(False, False)
    try:
        dialog.transient(parent.winfo_toplevel())
    except Exception:
        pass

    text = '' if message is None else str(message)
    detail = options.get('detail')
    if detail:
        text = text + '\\n\\n' + str(detail)
    tkinter.Label(dialog, text=text, font=('Helvetica', 15), bg='#ffffff',
                  justify='left', anchor='w', wraplength=420, padx=24, pady=20).pack(
        fill='both', expand=1)

    row = tkinter.Frame(dialog, bg='#ffffff')
    row.pack(padx=24, pady=(0, 20))

    def _em_x11_answer(name):
        answer[0] = name

    for name in names:
        button = tkinter.Button(row, text=name.capitalize(),
                                font=('Helvetica', 16), padx=28, pady=12,
                                default='active' if name == default_name else 'normal')
        button.configure(command=lambda n=name: _em_x11_answer(n))
        button.pack(side='left', padx=8)

    dialog.bind('<Return>', lambda event: _em_x11_answer(default_name or names[0]))
    if 'cancel' in names:
        dialog.bind('<Escape>', lambda event: _em_x11_answer('cancel'))

    dialog.update_idletasks()
    width = dialog.winfo_reqwidth()
    height = dialog.winfo_reqheight()
    x = parent.winfo_rootx() + max(0, (parent.winfo_width() - width) // 2)
    y = parent.winfo_rooty() + max(0, (parent.winfo_height() - height) // 2)
    dialog.geometry('+%d+%d' % (x, y))
    dialog.lift()
    dialog.update_idletasks()

    try:
        while answer[0] is None:
            _em_x11_pump_events(parent.tk)
            _em_x11_run_pending()
            if answer[0] is None:
                run_sync(asyncio.sleep(0.005))
    finally:
        try:
            dialog.destroy()
        except Exception:
            pass

    return answer[0] if answer[0] is not None else 'ok'

_em_x11_messagebox._show = _em_x11_messagebox_show

# Modal file and colour pickers.
#
# tk_getOpenFile, tk_getSaveFile, tk_chooseDirectory and tk_chooseColor
# enter the same Tcl wait as tk_messageBox, so the four Python entry points
# get the message box treatment: a Toplevel dialog whose loop pumps Tk,
# runs queued callbacks and yields every 5 ms. The file pickers return a
# path string or an empty string, and the colour chooser returns an
# (rgb, '#rrggbb') pair or (None, None), which is what the tkinter modules
# already produce.
import os as _em_x11_os
import tkinter.filedialog as _em_x11_filedialog
import tkinter.colorchooser as _em_x11_colorchooser

def _em_x11_picker_parent(master, options):
    parent = options.get('parent') or master or tkinter._default_root
    if parent is None:
        raise RuntimeError('dialog: no default root window')
    return parent

def _em_x11_picker_place(dialog, parent):
    dialog.update_idletasks()
    width = dialog.winfo_reqwidth()
    height = dialog.winfo_reqheight()
    x = parent.winfo_rootx() + max(0, (parent.winfo_width() - width) // 2)
    y = parent.winfo_rooty() + max(0, (parent.winfo_height() - height) // 2)
    dialog.geometry('+%d+%d' % (x, y))
    dialog.lift()
    dialog.update_idletasks()

def _em_x11_picker_run(dialog, parent, done):
    _em_x11_picker_place(dialog, parent)
    try:
        while not done[0]:
            _em_x11_pump_events(parent.tk)
            _em_x11_run_pending()
            if not done[0]:
                run_sync(asyncio.sleep(0.005))
    finally:
        try:
            dialog.destroy()
        except Exception:
            pass

_EM_X11_PICKER_CONFIRM = {'open': 'Open', 'save': 'Save', 'directory': 'Select'}
_EM_X11_PICKER_TITLE = {
    'open': 'Open File',
    'save': 'Save File',
    'directory': 'Choose a Directory',
}

def _em_x11_make_file_picker_show(mode):
    def _em_x11_file_picker_show(self, **options):
        self.options.update(options)
        self._fixoptions()
        settings = self.options
        parent = _em_x11_picker_parent(self.master, settings)
        title = settings.get('title') or _EM_X11_PICKER_TITLE[mode]
        initialdir = settings.get('initialdir') or _em_x11_os.getcwd()
        initialfile = settings.get('initialfile') or ''
        defaultextension = settings.get('defaultextension') or ''
        multiple = bool(settings.get('multiple')) and mode == 'open'
        current = [_em_x11_os.path.abspath(initialdir)]
        result = ['']
        done = [False]

        dialog = tkinter.Toplevel(parent)
        dialog.title(title)
        dialog.configure(bg='#ffffff', highlightbackground='#8a8a8a',
                         highlightthickness=1)
        dialog.resizable(False, False)
        try:
            dialog.transient(parent.winfo_toplevel())
        except Exception:
            pass

        tkinter.Label(dialog, text='Directory', font=('Helvetica', 15),
                      bg='#ffffff').pack(anchor='w', padx=24, pady=(18, 2))
        directory_row = tkinter.Frame(dialog, bg='#ffffff')
        directory_row.pack(fill='x', padx=24)
        directory_name = tkinter.StringVar(value=current[0])
        directory_entry = tkinter.Entry(directory_row, textvariable=directory_name,
                                        font=('Helvetica', 15), width=48)
        directory_entry.pack(side='left', fill='x', expand=1)

        def go_to_typed_directory():
            path = directory_name.get().strip()
            if path and _em_x11_os.path.isdir(path):
                enter_directory(path)

        tkinter.Button(directory_row, text='Go', font=('Helvetica', 14),
                       padx=16, pady=6,
                       command=go_to_typed_directory).pack(side='left', padx=(8, 0))
        tkinter.Button(directory_row, text='Up', font=('Helvetica', 14),
                       padx=16, pady=6,
                       command=lambda: enter_directory(
                           _em_x11_os.path.dirname(current[0]))).pack(side='left', padx=(8, 0))

        listing_frame = tkinter.Frame(dialog, bg='#ffffff')
        listing_frame.pack(fill='both', expand=1, padx=24, pady=(10, 10))
        listings = tkinter.Listbox(listing_frame, height=9, width=52,
                                   font=('Helvetica', 16), exportselection=False,
                                   activestyle='dotbox')
        listings.pack(side='left', fill='both', expand=1)
        listings_scroll = tkinter.Scrollbar(listing_frame, command=listings.yview)
        listings_scroll.pack(side='right', fill='y')
        listings.configure(yscrollcommand=listings_scroll.set)

        name_row = tkinter.Frame(dialog, bg='#ffffff')
        name_row.pack(fill='x', padx=24)
        tkinter.Label(name_row, text='Name', font=('Helvetica', 15),
                      bg='#ffffff').pack(side='left')
        file_name = tkinter.StringVar(value=initialfile)
        tkinter.Entry(name_row, textvariable=file_name, font=('Helvetica', 16),
                      width=42).pack(side='left', fill='x', expand=1, padx=(10, 0))

        def refresh():
            directory_name.set(current[0])
            listings.delete(0, tkinter.END)
            try:
                names = sorted(_em_x11_os.listdir(current[0]))
            except OSError:
                names = []
            parent_directory = _em_x11_os.path.dirname(current[0])
            if parent_directory and parent_directory != current[0]:
                listings.insert(tkinter.END, '../')
            for name in names:
                path = _em_x11_os.path.join(current[0], name)
                if _em_x11_os.path.isdir(path):
                    listings.insert(tkinter.END, name + '/' if mode != 'directory' else name)
                elif mode != 'directory':
                    listings.insert(tkinter.END, name)

        def enter_directory(path):
            path = _em_x11_os.path.normpath(path)
            if not _em_x11_os.path.isdir(path):
                try:
                    dialog.bell()
                except Exception:
                    pass
                return
            current[0] = path
            refresh()

        def select_entry(event=None):
            selection = listings.curselection()
            if not selection:
                return
            name = listings.get(selection[0])
            if name == '../':
                if mode == 'directory':
                    file_name.set('..')
                else:
                    enter_directory(_em_x11_os.path.dirname(current[0]))
                return
            if name.endswith('/'):
                directory = name[:-1]
                if mode == 'directory':
                    file_name.set(directory)
                else:
                    enter_directory(_em_x11_os.path.join(current[0], directory))
                return
            file_name.set(name)

        def confirm(event=None):
            name = file_name.get().strip()
            if not name:
                path = current[0] if mode == 'directory' else ''
            elif _em_x11_os.path.isabs(name):
                path = name
            else:
                path = _em_x11_os.path.join(current[0], name)
            path = _em_x11_os.path.normpath(path) if path else ''
            if mode == 'directory':
                if not path or not _em_x11_os.path.isdir(path):
                    try:
                        dialog.bell()
                    except Exception:
                        pass
                    return
            elif _em_x11_os.path.isdir(path):
                enter_directory(path)
                return
            elif not path:
                try:
                    dialog.bell()
                except Exception:
                    pass
                return
            if mode == 'save' and defaultextension and not _em_x11_os.path.splitext(path)[1]:
                path += defaultextension
            result[0] = path
            done[0] = True

        def cancel(event=None):
            result[0] = ''
            done[0] = True

        button_row = tkinter.Frame(dialog, bg='#ffffff')
        button_row.pack(fill='x', padx=24, pady=(0, 18))
        tkinter.Button(button_row, text=_EM_X11_PICKER_CONFIRM[mode],
                       font=('Helvetica', 16), padx=28, pady=12,
                       command=confirm).pack(side='right', padx=6)
        tkinter.Button(button_row, text='Cancel', font=('Helvetica', 16),
                       padx=28, pady=12,
                       command=cancel).pack(side='right', padx=6)

        listings.bind('<ButtonRelease-1>', select_entry)
        listings.bind('<Double-Button-1>', lambda event: confirm())
        dialog.bind('<Return>', confirm)
        dialog.bind('<Escape>', cancel)
        dialog.protocol('WM_DELETE_WINDOW', cancel)
        refresh()

        _em_x11_picker_run(dialog, parent, done)
        path = result[0]
        if path:
            self.options['initialdir'] = _em_x11_os.path.dirname(path)
            self.options['initialfile'] = _em_x11_os.path.basename(path)
        self.filename = path
        if mode == 'directory':
            self.directory = path
        if multiple:
            return (path,) if path else ()
        return path
    return _em_x11_file_picker_show

_em_x11_filedialog.Open.show = _em_x11_make_file_picker_show('open')
_em_x11_filedialog.SaveAs.show = _em_x11_make_file_picker_show('save')
_em_x11_filedialog.Directory.show = _em_x11_make_file_picker_show('directory')

_EM_X11_PICKER_COLORS = (
    ('Red', '#d94a4a'),
    ('Green', '#3fa34d'),
    ('Blue', '#4a7bd9'),
    ('Yellow', '#d9c34a'),
    ('Purple', '#9b4ad9'),
    ('Teal', '#4ad9c4'),
    ('Orange', '#e08a3c'),
    ('Gray', '#8a8a8a'),
)

def _em_x11_color_picker_show(self, **options):
    self.options.update(options)
    self._fixoptions()
    settings = self.options
    parent = _em_x11_picker_parent(self.master, settings)
    title = settings.get('title') or 'Choose a Color'
    initial = settings.get('initialcolor') or '#4a90d9'
    if isinstance(initial, tuple) and len(initial) == 3:
        initial = '#%02x%02x%02x' % initial
    result = [(None, None)]
    done = [False]

    dialog = tkinter.Toplevel(parent)
    dialog.title(title)
    dialog.configure(bg='#ffffff', highlightbackground='#8a8a8a',
                     highlightthickness=1)
    dialog.resizable(False, False)
    try:
        dialog.transient(parent.winfo_toplevel())
    except Exception:
        pass

    preview = tkinter.Frame(dialog, width=220, height=64, bg=str(initial),
                            relief='solid', bd=1)
    preview.pack(padx=24, pady=(20, 12))
    preview.pack_propagate(False)

    swatch_row = tkinter.Frame(dialog, bg='#ffffff')
    swatch_row.pack(padx=24)
    for label, value in _EM_X11_PICKER_COLORS:
        swatch = tkinter.Button(swatch_row, text=label, font=('Helvetica', 14),
                                bg=value, fg='#ffffff', padx=10, pady=8)
        swatch.configure(command=lambda chosen=value: choose_color(chosen))
        swatch.pack(side='left', padx=3)

    tkinter.Label(dialog, text='Colour value', font=('Helvetica', 15),
                  bg='#ffffff').pack(anchor='w', padx=24, pady=(14, 2))
    color_name = tkinter.StringVar(value=str(initial))
    color_entry = tkinter.Entry(dialog, textvariable=color_name,
                                font=('Helvetica', 16), width=16)
    color_entry.pack(anchor='w', padx=24)

    def choose_color(value):
        color_name.set(value)
        preview.configure(bg=value)

    def preview_typed_color(*args):
        try:
            preview.configure(bg=color_name.get().strip())
        except Exception:
            pass
    color_name.trace_add('write', preview_typed_color)

    def confirm(event=None):
        value = color_name.get().strip()
        try:
            red, green, blue = dialog.winfo_rgb(value)
        except Exception:
            try:
                dialog.bell()
            except Exception:
                pass
            return
        triplet = (red // 256, green // 256, blue // 256)
        result[0] = (triplet, '#%02x%02x%02x' % triplet)
        done[0] = True

    def cancel(event=None):
        result[0] = (None, None)
        done[0] = True

    button_row = tkinter.Frame(dialog, bg='#ffffff')
    button_row.pack(fill='x', padx=24, pady=18)
    tkinter.Button(button_row, text='OK', font=('Helvetica', 16),
                   padx=28, pady=12,
                   command=confirm).pack(side='right', padx=6)
    tkinter.Button(button_row, text='Cancel', font=('Helvetica', 16),
                   padx=28, pady=12,
                   command=cancel).pack(side='right', padx=6)

    dialog.bind('<Return>', confirm)
    dialog.bind('<Escape>', cancel)
    dialog.protocol('WM_DELETE_WINDOW', cancel)
    color_entry.focus_set()

    _em_x11_picker_run(dialog, parent, done)
    return result[0]

_em_x11_colorchooser.Chooser.show = _em_x11_color_picker_show
`);

  /* --- Stage: run the user's app ---
   *
   * runPythonAsync so the wasm call stack is JSPI-suspendable (required
   * for the run_sync inside the patched tkinter.Misc.after and the
   * shallow-suspend mainloop to actually park rather than fault).
   * Standard desktop tkinter / turtle / PySimpleGUI code is supported
   * unchanged: if the demo ends with `root.mainloop()`, this `await`
   * blocks here until a callback calls `root.quit()`, exactly as on
   * desktop. Post-mainloop Python (if any) then runs, and finally
   * control falls through to the JS-side pump below to keep widgets
   * alive after the demo function returns.
   */
  post({ type: 'ready' });

  /* Demo → host state channel. Demo code calls
   * js.__pyodideTkPublish(jsonString); the harness mirrors the payload on
   * globalThis.__pyodideTkDemoState and dispatches a
   * pyodide-tk-demo-state event on the page. A string keeps the payload
   * structured-clone safe and lets the demo pick its own schema. */
  (globalThis as Record<string, unknown>).__pyodideTkPublish = (json: string): void => {
    post({ type: 'demoState', json });
  };

  await py.runPythonAsync(demoCode);

  /* --- Stage: drain helper ---
   *
   * Going through tkinter.Tk()'s tkapp.dooneevent is mandatory for GIL
   * safety: Tkapp_DoOneEvent wraps Tcl_DoOneEvent with ENTER_TCL/LEAVE_TCL
   * which set _tkinter's `tcl_tstate` global so Tcl callbacks (button
   * -command, default <Configure> bindings, etc.) can re-enter Python via
   * PyEval_RestoreThread. Calling Tcl_DoOneEvent directly via ccall
   * fatals on the first such callback ("PyEval_RestoreThread: GIL is
   * released, current Python thread state is NULL"). Drain inside Python
   * so we pay only one PyProxy crossing per tick. Use tkinter._default_root
   * so the demo doesn't have to expose anything -- standard `tkinter.Tk()`
   * / `turtle.Screen()` both set _default_root automatically.
   */
  py.runPython(`
import js as _js
def _em_x11_drain(max_n=256):
    # IDLE deletes tkinter._default_root while it starts, so look it up
    # defensively instead of assuming the attribute exists.
    root = getattr(tkinter, "_default_root", None)
    if root is None:
        return 0
    n = 0
    while n < max_n:
        got = root.tk.dooneevent(2)
        if not got:
            break
        n += 1
    return n
`);
  const drain = py.runPython(`_em_x11_drain`) as (max: number) => number;
  drainRef = drain;

  /* --- Stage: settle ---
   *
   * Tk's realize/map/expose chain contains many `after 0` callbacks.
   * drain() calls dooneevent(DONT_WAIT) in a Python loop; the default
   * Unix notifier calls select(timeout=0) which returns immediately
   * via the overridden poll() in libem_x11_libc_override.so.
   * Multiple passes account for callbacks that queue new callbacks.
   */
  const SETTLE_MAX_PASSES = 20;
  let settled = false;
  for (let i = 0; i < SETTLE_MAX_PASSES; i++) {
    const n = drain(1024);
    if (n === 0) { settled = true; break; }
  }
  if (!settled) {
    logToMain(`settle: still draining after ${SETTLE_MAX_PASSES} passes`);
  }
}
