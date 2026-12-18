#!/usr/bin/env bash
# Build the two wait-core probes and the scheduler under test.
#   probe-jspi.js   sync backend, suspends inside em_x11_wait
#   probe-async.js  polling backend, em_x11_wait returns SUSPEND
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

"$EMCC" "${COMMON[@]}" \
  -sJSPI=1 \
  -sJSPI_EXPORTS='probe_wait,probe_dialog,probe_wait_window_budgeted,em_x11_wait_for_window_gone' \
  -o "$HERE/probe-jspi.js"

"$EMCC" "${COMMON[@]}" \
  -DEM_X11_HAVE_JSPI=0 \
  -o "$HERE/probe-async.js"

echo "built probe-jspi.js, probe-async.js and scheduler.js"
