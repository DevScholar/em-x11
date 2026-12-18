#!/usr/bin/env bash
# Run the screen resize and twm + Tk drag probe headless.
#
# Builds the C protocol probe (tools/probes/screen/screen-probe target)
# and the page bundle, serves the repo root, and lets headless Chrome
# drive a Host with twm and a Tk runtime. The page reports over HTTP,
# same as the other probes, because virtual time does not drive wasm
# timers reliably.
#
# Prerequisites:
#   pnpm build:native                 builds the X11 archives the probe links
#   apps/tcldide runtime-tk           Tk client the drag check spawns
# The script rebuilds both artifacts incrementally, so a source change
# reaches the run without a manual step.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
# shellcheck disable=SC1091
source "$HERE/../lib.sh"
PORT="${PORT:-$(pick_port)}"
RUN_DIR="$(make_run_dir screen-probe)"
PROFILE="$RUN_DIR/chrome-profile"
RESULT_FILE="$RUN_DIR/result.json"
CHROME="${CHROME:-/opt/google/chrome/chrome}"
TK_RUNTIME="$ROOT/apps/tcldide/build/artifacts/tcldide-runtime-tk/tcldide-runtime-tk.js"
BUNDLE="$HERE/build/probe-screen.js"

if [ ! -f "$TK_RUNTIME" ]; then
  echo "missing $TK_RUNTIME -- build the tcldide Tk runtime first" >&2
  exit 1
fi
if [ ! -x "$CHROME" ]; then
  echo "chrome not found at $CHROME (override with CHROME=...)" >&2
  exit 1
fi
if ! command -v emcmake >/dev/null 2>&1; then
  if [ -n "${EMSDK:-}" ] && [ -f "$EMSDK/emsdk_env.sh" ]; then
    # shellcheck disable=SC1091
    source "$EMSDK/emsdk_env.sh" >/dev/null 2>&1
  fi
fi

BUILD_DIR="$ROOT/build"
if [ ! -f "$BUILD_DIR/CMakeCache.txt" ]; then
  echo "configuring $BUILD_DIR" >&2
  emcmake cmake -S "$ROOT" -B "$BUILD_DIR" \
    -DCMAKE_BUILD_TYPE=Release -DBUILD_EXAMPLES=ON >/dev/null
else
  # Keep the probe target present even when the tree was configured
  # without examples.
  cmake -S "$ROOT" -B "$BUILD_DIR" -DBUILD_EXAMPLES=ON >/dev/null
fi
cmake --build "$BUILD_DIR" --target screen-probe twm -j >/dev/null

node "$ROOT/node_modules/vite/bin/vite.js" build -c "$HERE/vite.config.ts" >/dev/null
if [ ! -f "$BUNDLE" ]; then
  echo "missing $BUNDLE after the Vite build" >&2
  exit 1
fi

rm -f "$HERE/result.json"
PROBE_RESULT="$RESULT_FILE" python3 "$HERE/../tk/serve.py" "$PORT" "${PROBE_TIMEOUT:-300}" &
SERVER=$!
trap cleanup_run EXIT
sleep 1

"$CHROME" \
  --headless=new \
  --no-sandbox \
  --disable-gpu \
  --disable-dev-shm-usage \
  --hide-scrollbars \
  --window-size=1280,900 \
  --user-data-dir="$PROFILE" \
  "http://127.0.0.1:$PORT/tools/probes/screen/index.html" >/dev/null 2>&1 &
BROWSER=$!

wait "$SERVER"
cp "$RESULT_FILE" "$HERE/result.json"
