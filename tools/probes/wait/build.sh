#!/usr/bin/env bash
# Build the wait-core probes and the scheduler under test.
#   probe-jspi.js   sync backend, suspends inside em_x11_wait
#   probe-async.js  polling backend, em_x11_wait returns SUSPEND
#   probe-side.js   side-module build, wake through a host sleep
#   probe-side.so   the same C sources as an actual SIDE_MODULE
#   probe-libpoll.js  the library poll.c with its read, close and dup2 wraps
#   probe-libpoll-lossy.js  the same library copy without the read wrap
#   scheduler.js    tsc build of src/runtime/scheduler.ts
# All are ES modules so the page and the Worker can import them.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"

EMCC="${EMCC:-emcc}"
TSC="$ROOT/node_modules/.bin/tsc"

if [ ! -x "$TSC" ]; then
  echo "tsc not found at $TSC, run pnpm install first" >&2
  exit 1
fi

"$TSC" "$ROOT/src/runtime/scheduler.ts" \
  --outDir "$HERE" \
  --target ES2022 \
  --module ES2022 \
  --moduleResolution bundler \
  --skipLibCheck \
  --strict

COMMON=(
  "$HERE/probe.c"
  "$HERE/probe_window.c"
  "$ROOT/native/em_x11/wait_core.c"
  "$ROOT/native/em_x11/dialog_wait.c"
  -I"$ROOT/native/em_x11"
  -I"$ROOT/native/include"
  -O1
  -sMODULARIZE=1
  -sEXPORT_ES6=1
  -sEXPORT_NAME=createWaitProbe
  -sENVIRONMENT=web,worker
  -sALLOW_MEMORY_GROWTH=1
  -sEXPORTED_RUNTIME_METHODS=['ccall']
)

JSPI_EXPORTS='probe_wait,probe_dialog,probe_wait_window_budgeted,em_x11_wait_for_window_gone,probe_poll_ready,probe_wait_for_eval_release'

# tcl-poll.c hands a probed byte back through __wrap_read and clears the
# slot in __wrap_close, so this build links both wraps and tells the unit
# they are there. Each definition belongs with its flag: the definition
# alone leaves __real_read or __real_close undefined, the flag alone leaves
# __wrap_read or __wrap_close undefined.
TCL_POLL_WRAP=(
  -DTCL_POLL_HAVE_READ_WRAP=1
  -DTCL_POLL_HAVE_CLOSE_WRAP=1
  -DTCL_POLL_HAVE_DUP2_WRAP=1
  -Wl,--wrap=read
  -Wl,--wrap=close
  -Wl,--wrap=dup2
)

"$EMCC" "${COMMON[@]}" \
  "$HERE/probe_poll.c" \
  "$ROOT/apps/tcldide/runtime/tcl-poll.c" \
  "${TCL_POLL_WRAP[@]}" \
  -sJSPI=1 \
  -sJSPI_EXPORTS="$JSPI_EXPORTS" \
  -o "$HERE/probe-jspi.js"

"$EMCC" "${COMMON[@]}" \
  -DEM_X11_HAVE_JSPI=0 \
  -o "$HERE/probe-async.js"

# The side-module build keeps emscripten_sleep, which this host replaces
# with a wake-aware sleep that publishes its resolver. The suite then
# checks that a producer wake ends the suspension before the interval. It
# also carries tcl-poll.c in its lossy shape: a side module cannot link the
# read wrap, so the unit states that it accepts the loss and counts every
# dropped byte with the probe time.
"$EMCC" "${COMMON[@]}" \
  "$HERE/probe_poll.c" \
  "$ROOT/apps/tcldide/runtime/tcl-poll.c" \
  -DTCL_POLL_ALLOW_LOSSY_PROBE=1 \
  -DEM_X11_SIDE_MODULE=1 \
  --js-library "$HERE/side-wake-library.js" \
  -sJSPI=1 \
  -sJSPI_EXPORTS="$JSPI_EXPORTS" \
  -o "$HERE/probe-side.js"

# An actual SIDE_MODULE, used only for the link-level assertions below:
# the wake path has to be present as a synchronous EM_JS call and the
# module must not import the async sleep it cannot resolve. No read or
# close wrap here: wasm-ld crashes when a side module wraps a symbol it
# imports, so this copy keeps the pre-pushback readiness path, states that
# it accepts the byte loss, and is not exercised.
"$EMCC" \
  "$HERE/probe.c" "$HERE/probe_window.c" "$HERE/probe_poll.c" \
  "$ROOT/native/em_x11/wait_core.c" "$ROOT/native/em_x11/dialog_wait.c" \
  "$ROOT/apps/tcldide/runtime/tcl-poll.c" \
  -I"$ROOT/native/em_x11" -I"$ROOT/native/include" \
  -O1 -fPIC -DEM_X11_SIDE_MODULE=1 -DTCL_POLL_ALLOW_LOSSY_PROBE=1 -sSIDE_MODULE=1 \
  -o "$HERE/probe-side.so"

# The library copy of poll.c, linked the way a demo links it: every wrap
# present, so __wrap_read serves the probed byte, __wrap_close drops the
# slot and the Display fd entry before the number is reused, and
# __wrap_dup2 drops the state of the descriptor dup2 replaces.
"$EMCC" \
  "$HERE/probe_lib_poll.c" \
  "$ROOT/native/em_x11/poll.c" \
  "$ROOT/native/em_x11/wait_core.c" \
  -I"$ROOT/native/em_x11" -I"$ROOT/native/include" \
  -O1 \
  -sMODULARIZE=1 \
  -sEXPORT_ES6=1 \
  -sEXPORT_NAME=createLibPollProbe \
  -sENVIRONMENT=web,worker \
  -sALLOW_MEMORY_GROWTH=1 \
  -sEXPORTED_RUNTIME_METHODS=['ccall'] \
  -sJSPI=1 \
  -Wl,--wrap=read \
  -Wl,--wrap=close \
  -Wl,--wrap=dup2 \
  -o "$HERE/probe-libpoll.js"

# The same library copy in its side-module shape: no wrap, so the unit
# states EM_X11_POLL_ALLOW_BYTE_LOSS and the fallback counts and times the
# bytes it drops. The suite checks the loss is visible instead of silent.
"$EMCC" \
  "$HERE/probe_lib_poll.c" \
  "$ROOT/native/em_x11/poll.c" \
  "$ROOT/native/em_x11/wait_core.c" \
  -I"$ROOT/native/em_x11" -I"$ROOT/native/include" \
  -O1 \
  -sMODULARIZE=1 \
  -sEXPORT_ES6=1 \
  -sEXPORT_NAME=createLibPollLossyProbe \
  -sENVIRONMENT=web,worker \
  -sALLOW_MEMORY_GROWTH=1 \
  -sEXPORTED_RUNTIME_METHODS=['ccall'] \
  -sJSPI=1 \
  -DEM_X11_POLL_ALLOW_BYTE_LOSS=1 \
  -o "$HERE/probe-libpoll-lossy.js"

# Resolve wasm-dis from the emcc that is actually in use.
EMCC_REAL="$(readlink -f "$(command -v "$EMCC")")"
WASM_DIS="$(dirname "$EMCC_REAL")/../bin/wasm-dis"
if [ -x "$WASM_DIS" ]; then
  DISASM="$("$WASM_DIS" "$HERE/probe-side.so")"
  # Match on the captured text rather than piping it into grep. The
  # disassembly is larger than a pipe buffer and grep -q exits on the first
  # match, so printf dies of SIGPIPE once, and with pipefail set the whole
  # check then reports a missing symbol that is in fact present.
  case "$DISASM" in
    *__asyncjs__*)
      echo "probe-side.so imports an async JS function, a side module cannot resolve it" >&2
      exit 1
      ;;
  esac
  case "$DISASM" in
    *emX11WakeWaiters*) ;;
    *)
      echo "probe-side.so has no wake slot, em_x11_wait_wake compiled empty" >&2
      exit 1
      ;;
  esac
  printf 'probe-side.so: wake slot present, no async import\n'
else
  echo "wasm-dis not found next to $EMCC, skipping the side-module link assertions" >&2
fi

echo "built probe-jspi.js, probe-async.js, probe-side.js, probe-side.so, probe-libpoll.js, probe-libpoll-lossy.js and scheduler.js"
