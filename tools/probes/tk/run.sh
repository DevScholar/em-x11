#!/usr/bin/env bash
# Run the Tk dialog probe headless.
#
# Requires the wasm runtime to be built first:
#   cd apps/tcldide && emcmake cmake -S . -B build -G Ninja && cmake --build build -j
#
# Chrome runs on real time and reports over HTTP, same as the wait probe,
# because virtual time does not drive wasm timers reliably.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
# shellcheck disable=SC1091
source "$HERE/../lib.sh"
PORT="${PORT:-$(pick_port)}"
RUN_DIR="$(make_run_dir tk-probe)"
PROFILE="$RUN_DIR/chrome-profile"
RESULT_FILE="$RUN_DIR/result.json"
CHROME="${CHROME:-/opt/google/chrome/chrome}"
RUNTIME="$ROOT/apps/tcldide/build/artifacts/tcldide-runtime-tk/tcldide-runtime-tk.js"

if [ ! -f "$RUNTIME" ]; then
  echo "missing $RUNTIME -- build the tcldide runtime first" >&2
  exit 1
fi
if [ ! -x "$CHROME" ]; then
  echo "chrome not found at $CHROME (override with CHROME=...)" >&2
  exit 1
fi
if ! command -v node >/dev/null 2>&1; then
  echo "node not found; the host bundle check needs it" >&2
  exit 1
fi

# The runtime inlines the default Host. Refuse to run against a bundle
# that predates the sources it was built from.
node "$HERE/artifacts.mjs" --check host

rm -f "$HERE/result.json"
PROBE_RESULT="$RESULT_FILE" python3 "$HERE/serve.py" "$PORT" "${PROBE_TIMEOUT:-240}" &
SERVER=$!
trap cleanup_run EXIT
sleep 1

"$CHROME" \
  --headless=new \
  --no-sandbox \
  --disable-gpu \
  --disable-dev-shm-usage \
  --user-data-dir="$PROFILE" \
  "http://127.0.0.1:$PORT/tools/probes/tk/index.html" >/dev/null 2>&1 &
BROWSER=$!

wait "$SERVER"
cp "$RESULT_FILE" "$HERE/result.json"
