# Why Tk Common Dialogs Freeze

## Symptom

Opening any standard Tk dialog (filedialog, messagebox, colorchooser) either throws
`SuspendError: trying to suspend JS frames` or freezes the app. Both share the same
root cause: **JSPI suspension cannot be triggered from a side module.**

## Root Cause

Two contradictory requirements:

- To process X11 requests, the worker must yield to the browser event loop via JSPI.
- To yield via JSPI, the call stack must be contiguous Wasm frames — no JS frames between them.
- Side modules ALWAYS insert JS trampolines on every cross-module call (Emscripten's dynamic linker requires this). JSPI can't save JS frames → SuspendError.
- Side-module JS imports lack JSPI suspending attributes in Pyodide's `loadDynlib` path. A returned Promise is discarded → freeze.
- Blocking the worker without JSPI (spin, Atomics.wait) starves the em-x11 compositor — the main thread's request pipeline isn't autonomous; it depends on the worker yielding to run the browser event loop.

## Why tcldide Works

tcldide links Tcl, Tk, and poll.c into a single wasm module. `JSPI_EXPORTS` wraps entry
points with `WebAssembly.promising`, and the entire stack from entry to `emscripten_sleep`
is contiguous Wasm — no cross-module trampolines, no ctypes FFI.

pyodide-tk has 5+ separate `.so` instances. Every cross-module call inserts a JS trampoline.
Every ctypes FFI call creates a JS→Wasm boundary without `WebAssembly.promising`.

## Experiments by Approach

### Poll-level yield mechanisms

Attempted ctypes callback → run_sync, emscripten_sleep from side module, custom Promise
import, usleep, Atomics.wait, dlsym Tcl_Eval/PyRun_SimpleString, and extern Python C API.

All fail via one of three modes:

- **SuspendError (JS frame)**: ctypes addFunction creates a JS wrapper. dlsym at runtime
  creates JS trampolines. Even load-time `extern` side→main imports go through JS stubs.
  Every cross-module call path has a JS frame JSPI can't save.

- **Freeze (no JSPI attrs)**: Side-module `emscripten_sleep` returns a Promise, but
  Pyodide's `loadDynlib` doesn't preserve suspending attributes — the Promise is silently
  discarded. Verified identically across three separate experiments.

- **Freeze (no browser event loop)**: `usleep` is pure Wasm — never hits a JS import.
  `Atomics.wait` blocks the worker but the main thread's compositor isn't an autonomous
  rAF loop; it waits for worker signals. X11 requests written before the block sit
  unprocessed, so `WaitForConfigureNotify` loops forever.

### Tcl-level interception

Attempted Python `tk.call` wrapper, Tcl `createcommand` tkwait replacement, and Python
tkwait override via `createcommand` with `run_sync` yielding.

- Python tk.call wrapper: freeze. Standard dialogs call `tk_getOpenFile`/`tk_messageBox`
  which do `tkwait` internally in C/Tcl — the wrapper never sees `tkwait`.

- Tcl createcommand replacement: freeze. `WaitForConfigureNotify` blocks during
  `Tk_MapWindow` before `tkwait` is ever reached.

- Python tkwait via createcommand: SuspendError. The Tcl→Python call path crosses a
  side→main module boundary with a JS trampoline. Any Python function invoked from Tcl
  (createcommand, button -command, variable trace) has this JS frame — JSPI can't suspend
  through it.

### Link-time --wrap overrides

`-Wl,--wrap=TkUnixDoOneXEvent` replaced the blocking `select()` call with non-blocking
event drain + immediate return. **Success** — `WaitForConfigureNotify` no longer blocks;
the dialog proceeds past `Tk_MapWindow`. The mechanism cleanly patches exported Tk symbols
from tracked source files without touching upstream code.

`-Wl,--wrap=Tk_TkwaitObjCmd` replaced blocking `tkwait` with `TCL_DONT_WAIT` polling.
**OOM** — tens of thousands of iterations allocate Tcl event structures before timeout
elapses. Events never arrive anyway because the worker never yields to the browser loop.

### JSPI import wrapping

Injected `new WebAssembly.Suspending(fn)` into `wasmImports` so side-module imports
trigger JSPI suspension. **Partial progress**: JSPI now recognizes the suspending import
and attempts suspension (vs. silently ignoring the raw function). But `trampoline_call`
JS frames at every cross-module boundary still cause SuspendError.

Three follow-ons tried eliminating those trampolines: force JS trampoline fallback
(disable wasm trampoline module), direct `wasmTable.set` (bypass addFunction JS wrapper).
All produce the same SuspendError — JS frames come from multiple sources (import stubs,
proxyHandler.get, multiple trampoline crossings), not just one. The trampoline is a
fundamental component of Emscripten's dynamic linker; it can't be eliminated via runtime
patching.

### Main-module JSPI + GOT bridge

Compiled Pyodide main with `-sJSPI=1`, added `pyodide_poll_yield()` in the main module
calling `emscripten_sleep`. Side modules call it via Wasm GOT (pure Wasm→Wasm, no JS
boundary). **New error**: `SuspendError: trying to suspend without WebAssembly.promising`
(changed from "trying to suspend JS frames"). JSPI is active and the import wrapping
is correct. But ctypes FFI enters side-module Wasm as a raw function — without
`WebAssembly.promising`. The new JSPI spec requires promising on the immediate JS caller;
it's not transitive through intermediate JS→Wasm→JS→Wasm transitions.

## Fix Directions

**Proven viable:**
- `--wrap TkUnixDoOneXEvent` bypasses `WaitForConfigureNotify`. Clean, source-tracked.
  Only removes one blocking point — `tkwait` and other synchronous X11 roundtrips remain.

**Ruled out:**
- All JSPI-based approaches from side modules — architecturally impossible without
  redesigning Emscripten's dynamic linker.
- Non-blocking `tkwait` without a yield mechanism — tight spin exhausts memory.

**Remaining options:**
- **Browser-native dialogs**: Use `<input type="file">`, `window.confirm()`, etc. relayed
  to Python. No Tcl blocking event loop. Simplest and most reliable.
- **Atomics.wait + autonomous compositor**: Make the main thread's rAF loop drive the
  compositor independently of worker signals. Worker uses `Atomics.wait` in poll().
  Requires compositor architecture changes and SAB input ring.
- **SAB input ring + C-level tkwait with composeNow**: Worker calls `composeNow()`
  synchronously via EM_JS after each `Tcl_DoOneEvent(TCL_DONT_WAIT)`. Main thread writes
  input to SAB ring, C reads directly. Avoids both JSPI and compositor changes, but
  needs SAB plumbing.

## Current Status (2026-06-26)

### Blocker: Pyodide main module JSPI → SuspendError

All Pyodide npm packages (0.27.7 through 314.0.1) now ship the main module built
with `-sJSPI=1`.  `loadPyodide()` itself fails with
`SuspendError: trying to suspend without WebAssembly.promising` — before any side
module or em-x11 code loads.  This blocks **all** approaches, including Option C
(SAB ring).

Root cause: Emscripten's "sandwich problem" — JS frames (from ctypes, late-binding
symbols, function pointer casts) between `WebAssembly.promising()` entry and
`suspend` point cause SuspendError.

The packages named above go up to 314.0.1. The app now pins pyodide 314.0.8,
and `loadPyodide()` loads there, so the blocker no longer applies to the
Python entry points the later sections describe. The sections below record the
work that removed the need to suspend from that stack shape.

### Upstream dependencies

| Item | Status | Link |
|------|--------|------|
| Sandwich problem | Open | [emscripten#26758](https://github.com/emscripten-core/emscripten/issues/26758) |
| Late-binding symbols fix | Open | [emscripten#23619](https://github.com/emscripten-core/emscripten/pull/23619) |
| Side→main JSPI suspend | Merged | [emscripten#23581](https://github.com/emscripten-core/emscripten/pull/23581) |

After these land, Pyodide's `loadDynlib` will also need to wrap side-module
exports with `WebAssembly.promising` so ctypes→side module→suspend chains work.
At that point, `emscripten_sleep` in poll.c should work directly, no SAB ring
needed.

## Message boxes, 2026-12-16

The boundary problem above is still real. A Tk callback runs under Tcl
frames, and `tkwait` reaches `libem_x11`'s `poll()` from there. JSPI refuses
to suspend across the JS trampolines between the side modules and Pyodide, so
the first message box killed the worker with `SuspendError: trying to suspend
JS frames`.

The worker runtime in `src/worker.ts` now avoids that stack shape.

- `tkinter.Misc._register` defers command callbacks that carry no
  substitution. The Tcl command appends the callback and its arguments to a
  queue, and the pump calls it on the next tick from the top of the Python
  stack, where only main module frames are live. A modal loop opened there
  can yield with `run_sync`, the same mechanism the patched mainloop already
  uses. Callbacks reached outside a Tcl dispatch still run immediately, so
  variable traces keep their synchronous behaviour.
- `tkinter.messagebox._show` is routed to a Toplevel dialog with its own
  event loop. The loop drains with `dooneevent(DONT_WAIT)`, runs queued
  callbacks and yields every 5 ms. The return names are the ones
  `tkinter.messagebox` expects, so `showinfo`, `askokcancel` and the other
  six helpers are unchanged at the call site.

A dialog that stops the heartbeat or the animation frame counter while it is
open is the failure this fix removes.

## File and colour pickers, 2026-12-17

`tkinter.filedialog` and `tkinter.colorchooser` had the same problem. Their
`Open`, `SaveAs`, `Directory` and `Chooser` classes call `tk_getOpenFile`,
`tk_getSaveFile`, `tk_chooseDirectory` and `tk_chooseColor`, and each of
those commands waits inside Tk until the dialog closes.

The worker runtime now replaces the `show` method of those four classes with
a Toplevel dialog that uses the message box loop. The file pickers list the
current directory from `os.listdir`, which reaches the MEMFS tree, and return
the path typed or selected in the Name entry. The colour chooser shows named
swatches plus an editable colour value and returns the RGB triplet and the
`#rrggbb` string read from the preview widget. Cancelling returns the same
values stock tkinter returns, an empty string for the pickers and
`(None, None)` for the colour chooser.

The four pickers behave the same way as the two message boxes. A dialog
that stops the heartbeat or the animation frame counter is the failure to
look for, and the value the main window shows after close is the result to
check.

Direct Tcl calls such as `tk_messageBox`, `tk_getOpenFile` or `tk_chooseColor`
from a Tcl script still keep the old shape, because those commands bypass the
Python entry points.

## IDLE About box, 2026-12-17

The About box in IDLE ends `help_about.AboutDialog.__init__` with
`self.wait_window()`. `tkinter` implements that as `tkwait window`, which loops
inside Tk's C code and blocks in the notifier's `poll()`. A probe at the
`wait_window` entry showed the call arriving with a Tcl callback below the
Python stack, because the Help menu entry generates `<<about-idle>>` and the
binding runs the constructor synchronously. From that stack the poll yield
callback reaches `run_sync` with the side module JS trampolines still live, and
Pyodide stops with `SuspendError: trying to suspend JS frames`. The About
window never reached its first pump tick.

`tkinter.Misc.wait_window` is now replaced. Callbacks registered through
`tkinter.Misc._register` are wrapped so the runtime knows when a Python frame
sits below Tcl frames. `wait_window` called on that stack queues
`_em_x11_wait_window_loop` for the pending runner and returns, and the runner
starts the loop after the binding has returned, on the top of the Python
stack. Called anywhere else, the loop runs directly. The loop pumps with
`dooneevent(DONT_WAIT)`, runs the queued callbacks and yields every 5 ms until
the window is gone, so the dialog stays modal and the heartbeat keeps
advancing.

The IDLE demo also opens an About box. It generates `<<about-idle>>` on the
editor's Text widget, which is the dispatch the Help menu performs. The
heartbeat must keep counting while the box is open and the box must close.
