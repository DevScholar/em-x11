#!/usr/bin/env bash
# Run the Tcl-only base probe headless.
#
# The base runtime comes from the tcldide cmake build:
#   cd apps/tcldide && cmake --build build -j
#
# The page loads tcldide-runtime-base on its own, with no Tk and no em-x11
# Host, so this is the only suite that exercises the base artifact. It
# reports over HTTP because headless virtual time does not drive wasm
# timers reliably, the same as the other probes.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
# shellcheck disable=SC1091
source "$HERE/../lib.sh"
PORT="${PORT:-$(pick_port)}"
RUN_DIR="$(make_run_dir base-probe)"
PROFILE="$RUN_DIR/chrome-profile"
RESULT_FILE="$RUN_DIR/result.json"
CHROME="${CHROME:-/opt/google/chrome/chrome}"
RUNTIME="$ROOT/apps/tcldide/build/artifacts/tcldide-runtime-base/tcldide-runtime-base.js"

if [ ! -f "$RUNTIME" ]; then
  echo "missing $RUNTIME -- build the tcldide runtime first" >&2
  exit 1
fi
if [ ! -x "$CHROME" ]; then
  echo "chrome not found at $CHROME (override with CHROME=...)" >&2
  exit 1
fi

# The Tk probe's server already uses the repo root as its document root and
# maps the wasm and data types, so both pages share it.
rm -f "$RESULT_FILE"
PROBE_RESULT="$RESULT_FILE" python3 "$HERE/../tk/serve.py" "$PORT" "${PROBE_TIMEOUT:-120}" &
SERVER=$!
trap cleanup_run EXIT
sleep 1

"$CHROME" \
  --headless=new \
  --no-sandbox \
  --disable-gpu \
  --disable-dev-shm-usage \
  --user-data-dir="$PROFILE" \
  "http://127.0.0.1:$PORT/tools/probes/base/index.html" >/dev/null 2>&1 &
BROWSER=$!

wait "$SERVER"
cp "$RESULT_FILE" "$HERE/result.json"
