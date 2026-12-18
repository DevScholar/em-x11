# Where the poll and select yield lives

This note fixes one question that keeps coming back when a Tcl or Tk client
stops yielding to the browser: which object owns the yield, and how the final
link line is told to use it. There are two candidates.

- A separate compiled unit per yield policy, `wasm-poll-yield.c` and
  `wasm-idle-yield.c`, pulled in with `-Wl,--wrap=poll,--wrap=select`.
- The strong symbols in [poll.c](../native/em_x11/poll.c), which the linker
  picks because the archive is searched before the libc one.

Both were built and exercised with the toolchain in this sandbox (emcc 5.0.3,
clang 23.0.0git at `e5927fec`, wasm-ld from the same tree). The numbers below
are the measurements, not estimates.

## What the tree does today

`poll.c` defines `poll`, `ppoll`, `select` and `pselect` as strong symbols, and
`select` is implemented on top of `poll`. The same file also defines
`__wrap_poll` and `__wrap_select` as one line trampolines into those strong
definitions. No consumer passes `--wrap=poll` or `--wrap=select`: the wraps
in the tree are `--wrap=read`, `--wrap=close`, `--wrap=dup2` and
`--wrap=_exit` from `em_x11_finalize_demo`, plus `--wrap=read`,
`--wrap=close` and `--wrap=dup2` on the tcldide base link and on the
tcldide-runtime-tk link. The close and dup2 wraps drop a pending pushback
byte and the Display fd entry before the number is reused. Pyodide-tk passes
none of them; the side module shape states `EM_X11_POLL_ALLOW_BYTE_LOSS` and
counts the drop.

So the load bearing mechanism is the strong symbol. The trampolines exist for
one case only, a side module that has to call back into the main module's libc
version of `select`.

## Measurements

Each row is a small program built with emcc for node or as a side module. `our`
stands for an object that defines `select` and returns 4242, `wrap` for an
object that defines `__wrap_select` and returns 7777 after calling
`__real_select`, `third` for an archive that ships its own `select` returning
1111.

| Probe | Setup | Result |
| --- | --- | --- |
| libc only | no override | 0, Emscripten's non blocking stub |
| our object on the link line | strong | 4242 |
| our object inside a static archive | strong | 4242 |
| `--wrap=select` plus `__wrap_select` | wrap | 7777 |
| same binary, wrap flag left off | wrap | 0, no warning, no link error |
| two objects both defining `select` | split units | `duplicate symbol: select`, link fails |
| two archives both defining `select` | split units | first archive wins silently |
| third party archive before ours | strong | 1111, ours never runs, no warning |
| third party archive after ours | strong | 4242 |
| third party archive with wrap | wrap | 7777, composes over 1111 |
| indirect call through a function pointer | wrap | 7777, address references are rewritten too |
| `-flto` with strong symbols | strong | 4242 |
| `-flto` with wrap | wrap | 7777 |
| side module, wrap with the trampoline inside the module | wrap | links, imports `select` for `__real_select` |
| side module, wrap on a symbol the module does not define | wrap | wasm-ld crashes, SIGSEGV, no diagnostic |

## Reading of the results

The split unit option cannot carry two policies. `wasm-poll-yield.c` and
`wasm-idle-yield.c` would both have to define `poll` and `select`, and two
objects defining the same symbol do not link. Keeping them in archives makes
the linker pick the first one seen and say nothing, which is the same silent
outcome as the third party archive row above, except that the policy chosen is
decided by link order rather than by the code.

`--wrap` alone cannot be the only mechanism. Leaving the flag off produces no
build error and no warning, and the client quietly returns to Emscripten's
non blocking stub, which busy loops in Tcl. Every consumer would have to carry
the flag and there would be no way to notice a new one that forgot. The side
module path is worse: rewriting a symbol the module does not define crashes
wasm-ld on this toolchain, so the trampoline has to live in the same module,
which is what `poll.c` already does, and the import that survives is `select`
through `__real_select`.

The strong symbol needs no flag anywhere. It is what makes tcldide and
pyodide-tk yield today without their build files mentioning poll at all. Its
failure mode is link order, and the link order is set by our own CMake, so a
third party archive cannot silently take the slot unless someone puts it
before `libX11.a` on purpose.

LTO does not change either mechanism. Extending control to poll and select
separately buys nothing, because `select` is a conversion layer over `poll`
and any difference between them would be a bug rather than a policy. If they
ever need different probe strategies, that is two functions inside `poll.c`,
not two objects.

The diagnostic difference is small and points the same way. A missing wrap
flag is invisible. A duplicate strong definition is a hard error when the
objects are on the link line together and silent when they sit in archives.
Since the archive case is the one we control, and it is silent in both
directions, choose the arrangement with the smaller surface: one object, no
extra flag, one place to look.

## Decision

Keep the strong symbols in `poll.c` as the single yield object. Keep
`__wrap_poll` and `__wrap_select` as the narrow bridge for a side module that
must reach the main module's libc, and do not add a second unit that defines
`poll` or `select`.

The rules that follow from it.

- One object owns `poll`, `ppoll`, `select` and `pselect`, so one readiness
  checker and one wait policy. A second definition is a link error or a silent
  link order choice, and both are worse than a compile error.
- No consumer gets a new link flag. Anything that links `libX11.a` yields.
- The yield policy itself lives below `poll` in
  [wait_core.c](../native/em_x11/wait_core.c). `poll.c` converts arguments and
  delegates; it does not own a second copy of the interval table.
- A side module that cannot reach the library's suspension keeps
  `emscripten_sleep`, and a host that wants its own suspension installs one
  with `em_x11_wait_set_yield`.
- `tcl-poll.c` in `apps/tcldide/runtime` stays a trimmed copy for the Tcl only
  build, which links no X11. It keeps the fd readiness check and delegates the
  blocking wait to `wait_core.c`, so it does not carry a second interval table
  or a second wake policy. Its readiness fallback keeps the byte it reads in a
  per-fd pushback and serves it from its own `__wrap_read`, which the base
  target activates with `-Wl,--wrap=read`, because a pipe answers FIONREAD
  with EINVAL and the probe would otherwise eat a channel byte. Its close and
  dup2 hooks drop the slot of the number those calls release. The Tk target
  links the library copy in `poll.c` instead and carries the same three wraps,
  so it keeps the byte and clears the slot on close and dup2 as well. The
  side-module shape links no read wrapper, so `tcl-poll.c` states
  `TCL_POLL_ALLOW_LOSSY_PROBE` there and keeps counters for the dropped byte
  and the probe time.

What would change the decision: wasm-ld growing a working `--wrap` for
undefined imports in a side module, or a consumer that has to override
`select` for a library that also defines its own copy while keeping ours out.
Neither exists today.
