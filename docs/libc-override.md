# em-x11 libc overrides

em-x11 replaces a subset of Emscripten's libc with its own implementations
suited to the browser/wasm sandbox. Two strategies are used:

- **Strong symbol**: a function with the same name is defined in `libX11.a`.
  User `.o`/`.a` files are searched before libc, so the override wins at link
  time with no extra flags.
- **Linker wrap**: the final link line needs `-Wl,--wrap=<name>`. Every call
  site is redirected to `__wrap_<name>`; the original libc function remains
  reachable as `__real_<name>`.

Both wraps are baked into the `em_x11_finalize_demo` macro in
[cmake/em_x11_demo.cmake](../cmake/em_x11_demo.cmake), so downstream demos
get them automatically.

### Three consumer profiles

| Consumer | Link style | `--wrap=read` | `--wrap=close` | `--wrap=_exit` | Overrides active |
|---|---|---|---|---|---|
| em-x11 demos (twm, xcalc, glxgears) | `em_x11_finalize_demo` via port script | yes | yes | yes | all (poll + signals + process + fork) |
| tcldide-runtime-tk | `--use-port` via CMake | yes | yes | no | poll + signals + threading + pushback |
| tcldide-runtime-base | `tcl-poll.c` (trimmed copy) | yes | yes | no | poll/select only (no Display fd, no signals) |
| pyodide-tk side modules | `--whole-archive` relink into .so | no | no | no | poll + signals + threading + byte loss counters |

The `--wrap` flags are passed by `em_x11_finalize_demo` and, for `read`,
`close` and `dup2`, by the `tcldide-runtime-base` and `tcldide-runtime-tk`
links. In the pyodide-tk path `__wrap_read`, `__wrap_close`, `__wrap_dup2`
and `__wrap__exit` are dead code — they exist in the archive but are never
called because no call site is redirected to them. A side module is the one
shape that cannot carry the read wrap, so it defines
`EM_X11_POLL_ALLOW_BYTE_LOSS` instead; the fallback then drops the byte on
purpose and keeps counters for the drop and the probe time, so the loss is
measurable rather than silent. A side module that omits the definition does
not compile.

---

## poll / select ([poll.c](../native/em_x11/poll.c)) — strong symbols

**Necessity**: core-essential for all consumers. Every Tcl/Tk event loop calls
`select()`; without these overrides it never yields to the browser and
busy-loops. tcldide-runtime-base uses a trimmed copy
([tcl-poll.c](../apps/tcldide/runtime/tcl-poll.c)) without Display-fd
handling or signal delivery. It keeps a one-byte pushback per fd, served by
its own `__wrap_read`, because an Emscripten pipe answers FIONREAD with
EINVAL and the readiness probe would otherwise consume a channel byte. The
base link also carries `__wrap_close`, which drops the pending byte before
the descriptor is released, so a reused fd number cannot inherit a byte
from the closed stream and reach EOF one read late. `__wrap_dup2` drops the
same slot for the destination number, because dup2 closes that descriptor
without a separate close call.
tcldide-runtime-tk and pyodide-tk get the full version via libX11.a /
libX11.so. The full version carries the same one-byte pushback, served by
its own `__wrap_read`, and its `__wrap_close` drops both the pending byte
and the Display fd registry entry before the descriptor is released. The
Tk link carries `--wrap=read`, `--wrap=close` and `--wrap=dup2`, so the Tk
runtime keeps a probed byte and clears the slot a close or dup2 releases.
The demo link carries the same three flags. `__wrap_dup2` clears the same
two pieces of state for the number dup2 replaces.

Emscripten's `poll`/`select` lower to `__syscall_poll`, which only does a
non-blocking fd-readiness check. The em-x11 versions hand the blocking
case to the wait core ([wait_core.c](../native/em_x11/wait_core.c)),
which suspends the wasm stack with JSPI, providing real blocking
semantics.

Why the yield lives in this file and not in a separate unit linked with
`-Wl,--wrap=poll,--wrap=select` is settled in
[poll-select-yield.md](poll-select-yield.md), with the measurements that
decided it. The short version: two units that both define `poll` and
`select` do not link, a missing wrap flag is silent, and wrapping a symbol
a side module does not define crashes wasm-ld on the current toolchain.

| Function | Strategy | Consumers | Notes |
|---|---|---|---|
| `poll` | strong | all | Non-blocking probe, then the wait core |
| `ppoll` | strong | all | Same + `struct timespec` timeout + `sigmask` parameter compat |
| `select` | strong | all | Converts fd_sets → pollfds, delegates to `poll()`, converts back |
| `pselect` | strong | all | Same + `struct timespec` timeout + `sigmask` parameter compat |
| `__wrap_read` | **wrap** | demos and tcldide-runtime-tk | Drains the 1-byte pushback buffer that poll's FIONREAD fallback consumed |
| `__wrap_close` | **wrap** | demos and tcldide-runtime-tk | Drops the pushback byte and the Display fd entry before the descriptor is released |
| `__wrap_dup2` | **wrap** | demos and tcldide-runtime-tk | Drops the pushback byte and the Display fd entry of the destination number dup2 replaces |

`__wrap_read` is only active when `-Wl,--wrap=read` is on the link line,
which `em_x11_finalize_demo` and the tcldide-runtime-tk target inject. Even
then, it only triggers for non-Display fds — Display fds go through the
non-destructive ring-buffer path. In the pyodide-tk path this copy is dead
code; the base path defines its own `__wrap_read`, `__wrap_close` and
`__wrap_dup2` in `tcl-poll.c`.
`__wrap_close` follows the same rule: `-Wl,--wrap=close` from
`em_x11_finalize_demo` or the Tk target activates it, and without the flag it
is removed by `--gc-sections`. `__wrap_dup2` is the same again for
`-Wl,--wrap=dup2`, and it matters because dup2 releases the destination
descriptor without calling `close`, so the close hook never sees that number.

**Loop ownership**: the wait core keeps a frame stack. A blocking call
holds `EM_X11_LOOP_BLOCKING` for the whole wait, not just for each
suspension, so `em_x11_loop_is_blocking()` stays true across every
wakeup. `em_x11_is_blocking_in_poll()` reports the same state to the Tk
host, which uses it to keep its outer pump out of a nested loop.
`em_x11_loop_enter(EM_X11_LOOP_OUTER)` is refused while a blocking frame
is on the stack, which is the tkwait and tk_messageBox case.

An application entry that evaluates Tcl holds `EM_X11_LOOP_EVAL` for the
whole call, a dialog it suspends inside included. That frame is the same
lock the pump obeys, so `tcldide_eval` and its rAF pump cannot both
claim the event stream. A second entry is refused while the frame is on
the stack, because Tcl keeps `Tcl_Eval` on the wasm stack across the
suspension and does not support re-entering the interpreter from another
one. `tcldide_eval` turns the refusal into a Tcl error, which is the
deterministic answer a host can log and retry after the first call
returns. `em_x11_loop_is_evaluating()` reports the same state to C
callers. Nested loops inside the owning frame (`EM_X11_LOOP_NESTED`) are
not affected: tkwait and tk_messageBox keep stacking on it.

**Display fd registry**: `em_x11_poll_register_display_fd()` maps self-pipe
read ends to `Display*`. poll checks the ring buffer directly
(`event_head != event_tail`) rather than reading the pipe, preserving the
Linux poll() pure-observer contract. `__wrap_close` and `__wrap_dup2` drop
the entry, so an unrelated fd that reuses the number is not answered from a
dead Display.

---

## Wait core ([wait_core.c](../native/em_x11/wait_core.c)) — internal

**Necessity**: core-essential. Every blocking entry point in the library
(`poll`, `select`, `XNextEvent`, `XIfEvent`, `XPeekEvent`, `XMaskEvent`)
waits through `em_x11_wait()`. Before this, each of those had its own
`emscripten_sleep` loop, which meant four copies of the interval policy
and four chances to drift apart.

The callers pass a probe that answers "is the thing I wait for ready"
without consuming it. The core owns the clock, the interval policy
(10 / 2 / 1 ms as a deadline approaches, and 5 to 20 ms backing off for
an endless wait with nothing to service), and the loop frame.

Two backends, selected at compile time; one function never mixes them:

| Backend | Selected by | `em_x11_wait` behaviour |
|---|---|---|
| JSPI | `EM_X11_HAVE_JSPI=1`, the default under Emscripten | suspends until the probe reports ready, the deadline passes, or a producer calls `em_x11_wait_wake()`; callers stay synchronous |
| polling | `-DEM_X11_HAVE_JSPI=0` | probes once and returns `EM_X11_WAIT_SUSPEND`; the host drives the loop from JS with `waitForEvents()` |

A blocking call in the polling build cannot be served at all. It reports
once with the fix and surfaces `EINTR` from `poll`, rather than spinning
in wasm and pinning the worker.

| Symbol | Role |
|---|---|
| `em_x11_loop_enter` / `em_x11_loop_leave` | push and pop a loop frame |
| `em_x11_loop_is_blocking` | any blocking frame on the stack |
| `em_x11_loop_is_evaluating` | any evaluation frame on the stack |
| `em_x11_wait` | the wait itself |
| `em_x11_wait_set_yield` | replace the suspension with a host-supplied one; pyodide-tk installs one through `em_x11_poll_set_yield_fn` |
| `em_x11_pump_step` | JS-facing polling step; delivers signals and reports queue depth |
| `em_x11_wait_for_window_gone` | JS-facing dialog wait; returns once the window is destroyed (dialog_wait.c) |
| `em_x11_wait_backend_is_sync` | JS-facing build-mode query |

**Event budget**: a wait may carry an event service. The core calls it
once per event, at most `event_budget` times (default
`EM_X11_WAIT_DEFAULT_EVENT_BUDGET`, 8) between two suspensions, then
probes. The cap lives in the core, so a dispatcher that would happily
drain a full queue cannot keep the exit condition from being checked, and
a 0 ms timer flood cannot turn one wakeup into unbounded work. Callers
without an event dispatcher pass no service and are unaffected. No
library call site passes one yet, because Xlib does not dispatch; the Tcl
notifier will. `em_x11_wait_round_count()` and
`em_x11_wait_max_round_events()` report the last wait's rounds, which is
what a host needs to log a nested loop that keeps servicing events
without progress.

**Wake**: a suspension used to end only when its interval expired, so a
client that set the interval from its deadline kept waking to find
nothing, and a producer that queued an event just after a suspension
started paid the rest of the interval in latency. Three producers now call
`em_x11_wait_wake()`: `em_x11_event_queue_push`, `XDestroyWindow` and
`em_x11_signal_set_pending`. The call resolves the current suspension, so
the waiter probes on the same turn the state changed. A signal that
arrives when nothing is suspended is remembered until the next probe, and
several producers signalling before the waiter resumes merge into one
wakeup. `em_x11_wait_wake_count()` and `em_x11_wait_merged_count()` report
the last wait's signals, which is what a probe uses to show the coalescing
works.

Because a producer signal ends the suspension, an endless wait that the
wake path can reach arms the suspension once with
`EM_X11_WAIT_EVENT_ONLY` and never wakes on a timer. A suspension is
wake-capable when it is the library's own sleep, or a host yield installed
through `em_x11_wait_set_yield`, which defaults to wakeable. pyodide-tk is
such a host; it installs a Python asyncio sleep through
`em_x11_poll_set_yield_fn` and publishes the sleep's resolver in
`globalThis.emX11WakeWaiters`, so a wake ends it on the same turn and an
idle client runs no rounds. A host that cannot be woken keeps the deadline
interval on an endless wait, because nothing else could end it. A side
module without a host yield falls back to `emscripten_sleep`; its wake call
is still compiled and runs, as a synchronous EM_JS that resolves every
resolver registered in `globalThis.emX11WakeWaiters`. A host that registers
its sleep's resolver there gets the wake on the same turn, and its sleep
treats a negative interval as having no timer. A build with
`EM_X11_HAVE_JSPI=0` has no suspension to wake and compiles the call away.
`em_x11_loop_leave` also wakes when it pops an evaluation frame, which is
what lets a queued evaluation retry on the release instead of on a delay.

`em_x11_wait_for_window_gone` is the only entry a JS caller awaits while
it suspends, so Emscripten has to wrap it with `WebAssembly.promising`.
`em_x11_finalize_demo` adds it to `JSPI_EXPORTS` along with whatever the
demo passes in its own `JSPI_EXPORTS` argument. A caller that links the
archive without that helper must add the name itself; otherwise the call
runs on an unpromising stack and traps instead of suspending.

---

## Signals ([signal.c](../native/em_x11/signal.c)) — strong symbols

**Necessity**: core-essential. `em_x11_deliver_pending_signals()` is called
from `poll.c`, `event_queue.c`, and `notifier.c` at every cooperative yield
point. Without it those call sites would not compile. The `signal`/`sigaction`
overrides replace Emscripten's own signal machinery so the handler table is
owned by em-x11 and `em_x11_deliver_pending_signals` can dispatch correctly.

The browser has no kernel signal delivery, and wasm instructions cannot be
interrupted asynchronously. em-x11 delivers signals at cooperative yield
points (every `emscripten_sleep` return, every rAF tick return).

| Function | Strategy | Consumers | Notes |
|---|---|---|---|
| `signal` | strong | all | Own handler table; does not touch Emscripten's internal signal machinery |
| `sigaction` | strong | all | Same, honors `SA_RESETHAND` |
| `raise` | strong | all | Sets pending flag + synchronous delivery |
| `kill` | strong | all (cross-proc: twm only) | Same process → `raise()`; cross-process → forwarded to JS host via `onSignalDeliver` |
| `sigprocmask` | strong | all | API-compat no-op; signals are never truly blocked |
| `sigemptyset` | strong | all | |
| `sigfillset` | strong | all | |
| `sigaddset` | strong | all | |
| `sigdelset` | strong | all | |
| `sigismember` | strong | all | |
| `em_x11_deliver_pending_signals` | strong (internal) | all | Called after every yield in poll.c, event_queue.c, notifier.c |
| `em_x11_signal_set_pending` | strong (internal) | all | Called by `raise()`, ccall'd by JS host via `onSignalDeliver` |
| `em_x11_signal_on_child_exit` | EMSCRIPTEN_KEEPALIVE | **uncalled** | Entry point for JS host; no current caller |
| `em_x11_signal_on_alarm` | EMSCRIPTEN_KEEPALIVE | **uncalled** | Entry point for JS host; no current caller |
| `em_x11_signal_on_interrupt` | EMSCRIPTEN_KEEPALIVE | **uncalled** | Entry point for JS host; no current caller |
| `em_x11_signal_on_terminate` | EMSCRIPTEN_KEEPALIVE | **uncalled** | Entry point for JS host; no current caller |
| `em_x11_signal_on_pipe` | EMSCRIPTEN_KEEPALIVE | **uncalled** | Entry point for JS host; no current caller |

The five `em_x11_signal_on_*` EMSCRIPTEN_KEEPALIVE functions are not
currently called by any JS code.  The only cross-process signal path in use is
the host calling `em_x11_signal_set_pending` directly via ccall (see
`onSignalDeliver` in [host/index.ts](../src/host/index.ts)).  The wrappers
exist as documented API surface — the host *can* call them, and they're small
enough (~2 bytes each) that removing them isn't worth the risk of breaking a
future host implementation that might use them.

**Supported signals**: `SIGALRM`, `SIGCHLD`, `SIGINT`, `SIGPIPE`, `SIGTERM`,
`SIGUSR1`, `SIGUSR2`

**Delivery points**: `em_x11_deliver_pending_signals()` is called after every
yield return in poll.c, notifier.c, and event_queue.c. Re-entrant delivery
is prevented by the `g_in_delivery` guard.

---

## Process management ([fork.c](../native/em_x11/fork.c) + [process.c](../native/em_x11/process.c)) — strong symbols + wrap

**Necessity**: conditional — only twm (F_RESTART menu) and mwm use the full
vfork+exec pipeline.  In the tcldide and pyodide-tk paths, `process.c` and
large parts of `fork.c` are dead code.  They remain in `libX11.a` because the
archive is shared across all consumers; the linker only pulls in object files
that resolve referenced symbols.  A target that goes through the fork pass,
`examples/fork-hello` today, uses the kernel instead and never calls the
symbols below.  The section "Two process layers" states the split.

Emscripten's libc `fork` is a stub that returns `-1/ENOSYS`; its `exec*`
functions are *weak* stubs returning `-1/ENOSYS`.  em-x11 provides strong
definitions that replace the weak stubs when linked.

| Function | Strategy | File | Consumers | Notes |
|---|---|---|---|---|
| `fork` | strong | fork.c | host path | Returns `-1/ENOSYS`. Fork targets do not call it, because the pass rewrites the call sites. |
| `vfork` | strong | fork.c | twm only | setjmp/longjmp simulation: child borrows parent address space until `exec` or `_exit` |
| `posix_spawn` | strong | fork.c | twm (menu spawn) | JS host creates a new wasm Module instance |
| `posix_spawnp` | strong | fork.c | twm (menu spawn) | Same, PATH search handled by JS host |
| `execvp` | strong | process.c | twm, mwm | Tells JS host to kill+respawn the current connection |
| `execv` | strong | process.c | twm, mwm | Same |
| `execvpe` | strong | process.c | twm, mwm | Same |
| `__wrap__exit` | **wrap** | fork.c | twm vfork children | vfork child calling `_exit` longjmps back to parent instead of killing wasm |

**vfork flow** (only twm F_RESTART exercises this):
1. `vfork()` calls `setjmp()` to save the parent resume point.
2. `setjmp` returns 0 → child path, `g_vfork_active=1`.
3. Child calls `exec*()` → process.c clears vfork state then exits; JS host respawns.
4. Child calls `_exit()` → `__wrap__exit` detects `g_vfork_active`, longjmps back
   to vfork's setjmp.
5. `setjmp` returns non-zero → parent resumes.

`__wrap__exit` is only active when `-Wl,--wrap=_exit` is on the link line,
which only `em_x11_finalize_demo` injects.  In the tcldide and pyodide-tk
paths, `__wrap__exit` is dead code — no call site is redirected to it.

**Current consumers**: twm (F_RESTART menu uses `execvp` + `vfork`; menu
launches use `posix_spawn`), mwm (WmFunction.c uses `execvp`).

---

## Exit cleanup ([em-x11-exit-hook.js](../native/src/lib/em-x11-exit-hook.js)) — post-js Module.onExit

When a wasm process calls `exit()`, the host must tear down its windows and
push `DestroyNotify` to cross-connection parents (e.g. twm) so their frames
disappear.  This section documents the exit interception chain and why only
one mechanism works in JSPI builds.

### JSPI exit chain

In JSPI builds, Emscripten's exit path is entirely inside the generated JS:

```
C exit(0) → wasmImports.exit → exitJS → _proc_exit → Module.onExit → quit_/ExitStatus
```

Only `Module.onExit` is interceptable by post-js — every other link in the
chain is either captured by the wasm instance at instantiation time or
hardcoded by Emscripten after library insertion.

### Why other approaches don't work in JSPI

| Approach | Why it fails |
|---|---|
| JS-library `_exit` override | Emscripten 5.0.3 hardcodes `var _exit = exitJS;` **after** library insertion, overwriting whatever the library defined |
| post-js `wasmImports.exit`/`_exit` patching | The wasm module is instantiated (`createWasm`) before post-js runs; the instance already captured the original `exitJS` — reassigning properties on `wasmImports` doesn't affect the running instance |
| C `--wrap=_exit` (fork.c) | C `exit()` calls `wasmImports.exit` directly as a wasm import — it never touches the C `_exit()` symbol, so the linker redirect is bypassed. `__wrap__exit` is **only** reached when C code calls `_exit()` explicitly (e.g. vfork children) |

### How it works

**[em-x11-exit-hook.js](../native/src/lib/em-x11-exit-hook.js)** (post-js) hooks
`Module.onExit`, which `_proc_exit` calls synchronously before throwing
`ExitStatus`.  The hook reads `EmX11Host.connId` — set by the EM_JS
`em_x11_js_open_display` in [bridges.c](../native/em_x11/bridges.c) — and
calls `Host.closeDisplay()`, which triggers `ConnectionManager.close()`:
destroying all owned windows, pushing `DestroyNotify` to cross-connection
subscribers, and running a final `composeNow()` to clear the canvas.

`Module.onExit` fires only when the runtime is allowed to exit. A host page
keeps the runtime alive after `main` returns by default, which is also
Emscripten's own default and what the link that inlines the host bundle through
`--pre-js` already does. Set `Module['emX11KeepAlive'] = false`, or the
Emscripten flag `Module['noExitRuntime'] = false` that `loadWasm` passes, when
the page should end with `main`.

### connId tracking

The EM_JS bridges in [bridges.c](../native/em_x11/bridges.c) maintain
`EmX11Host.connId` so the post-js exit hook can find the connection without
calling into C (which may be mid-unwind):

- `em_x11_js_open_display` sets `EmX11Host.connId = info.connId`
- `em_x11_js_close_display` clears `EmX11Host.connId = 0`

---

---

## Two process layers

`fork`, `waitpid`, `exec` and the pipe and signal calls have two
implementations, and a target uses exactly one of them.

The fork pass in [tools/fork-pass](../tools/fork-pass) rewrites a program's
calls into requests that the kernel in
[fork_kernel.c](../native/em_x11/fork_kernel.c) serves, so the process image is
forked inside one wasm instance. That path exists only for a target that goes
through `em_x11_add_fork_source`, and `examples/fork-hello` is the only one.
Programs on that path do not reach the `fork` stub in `fork.c`, because the
pass replaces every call site before the module is linked.

Every other target, twm included, keeps the host path in
[fork.c](../native/em_x11/fork.c) and
[process.c](../native/em_x11/process.c). There `execvp` tells the JS host to
replace the connection through `em_x11_js_exec_self`, `posix_spawn` maps to the
host's `onPosixSpawn`, `vfork` is the setjmp shim, and `fork` returns `ENOSYS`.
twm's Restart menu item is the only caller that depends on this, and it works
because the host starts a new module for the restarted twm instead of replacing
an image inside the running one.

Moving twm onto the kernel would mean running the pass over twm's 17 sources,
which needs the per-target include paths, `config.h` and `-w` carried into the
bitcode pipeline, and `em_x11_add_fork_source` takes only source paths plus
`native/include` today. Until that exists, a target chooses a layer by whether
it calls `em_x11_add_fork_source`, and the master table marks the host-only
symbols with H.

## Master table

Necessity key: **E** = essential (all consumers), **D** = demo and tcldide-runtime-tk (wrap active), **T** = twm/mwm only,
**H** = host path only (targets that do not run the fork pass), **U** = currently uncalled,
**R** = redundant with Emscripten libc.

| Category | Function | Mechanism | File | Necessity |
|---|---|---|---|---|
| Wait | `em_x11_wait` | strong (internal) | wait_core.c | E |
| Wait | `em_x11_wait_wake` | strong (internal) | wait_core.c | E |
| Wait | `em_x11_loop_*` | strong (internal) | wait_core.c | E |
| Wait | `em_x11_pump_step` | EMSCRIPTEN_KEEPALIVE | event_queue.c | E (polling build) |
| Wait | `em_x11_wait_for_window_gone` | EMSCRIPTEN_KEEPALIVE | dialog_wait.c | E (dialog wait) |
| Wait | `em_x11_wait_backend_is_sync` | EMSCRIPTEN_KEEPALIVE | wait_core.c | E (polling build) |
| I/O | `poll` | strong | poll.c | E |
| I/O | `ppoll` | strong | poll.c | E |
| I/O | `select` | strong | poll.c | E |
| I/O | `pselect` | strong | poll.c | E |
| I/O | `read` | `--wrap=read` | poll.c | D |
| I/O | `close` | `--wrap=close` | poll.c | D |
| I/O | `dup2` | `--wrap=dup2` | poll.c | D |
| Signal | `signal` | strong | signal.c | E |
| Signal | `sigaction` | strong | signal.c | E |
| Signal | `raise` | strong | signal.c | E |
| Signal | `kill` | strong | signal.c | E |
| Signal | `sigprocmask` | strong | signal.c | E |
| Signal | `sigemptyset` | strong | signal.c | E |
| Signal | `sigfillset` | strong | signal.c | E |
| Signal | `sigaddset` | strong | signal.c | E |
| Signal | `sigdelset` | strong | signal.c | E |
| Signal | `sigismember` | strong | signal.c | E |
| Signal | `em_x11_deliver_pending_signals` | strong (internal) | signal.c | E |
| Signal | `em_x11_signal_set_pending` | strong (internal) | signal.c | E |
| Signal | `em_x11_signal_on_*` (5×) | EMSCRIPTEN_KEEPALIVE | signal.c | U |
| Process | `fork` | strong | fork.c | H (returns ENOSYS; fork targets are rewritten by the pass) |
| Process | `vfork` | strong | fork.c | H |
| Process | `posix_spawn` | strong | fork.c | H |
| Process | `posix_spawnp` | strong | fork.c | H |
| Process | `_exit` | `--wrap=_exit` | fork.c | H |
| Process | `execvp` | strong | process.c | H |
| Process | `execv` | strong | process.c | H |
| Process | `execvpe` | strong | process.c | H |
| Exit | `Module.onExit` | post-js hook | em-x11-exit-hook.js | D |
| GL | `glBegin`/`glEnd`/… | patch on gl4es | patches/gl4es/0001-keep-display-list-indices-in-client-memory.patch | glx demos only |

### Necessity summary

- **E (essential)**: Remove these and Tcl/Tk event loops break — busy-loops,
  signals don't dispatch, or the build fails on undefined symbols.
- **D (demo and tcldide-runtime-tk)**: Active when `--wrap` flags are set,
  which `em_x11_finalize_demo` and the tcldide-runtime-tk target do. Dead
  code in the pyodide-tk path.
- **H (host path only)**: Reached by targets that do not run the fork pass.
  twm's Restart menu and the host `posix_spawn` bridge are the current users.
  A fork target never calls these, because the pass replaces the call sites.
- **U (uncalled)**: EMSCRIPTEN_KEEPALIVE entry points with no current JS
  caller. Small enough to keep as documented API surface.
