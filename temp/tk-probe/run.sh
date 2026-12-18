#!/usr/bin/env bash
# Run the Tk dialog probe headless.
#
# Requires the wasm runtime to be built first:
#   cd apps/tcldide && emcmake cmake -S . -B build -G Ninja && cmake --build build -j
#
# Chrome runs on real time and reports over HTTP, same as temp/wait-probe,
# because virtual time does not drive wasm timers reliably.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
PORT="${PORT:-8801}"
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

rm -f "$HERE/result.json"
python3 "$HERE/serve.py" "$PORT" "${PROBE_TIMEOUT:-240}" &
SERVER=$!
trap 'kill "$SERVER" 2>/dev/null || true; kill "${BROWSER:-}" 2>/dev/null || true' EXIT
sleep 1

"$CHROME" \
  --headless=new \
  --no-sandbox \
  --disable-gpu \
  --disable-dev-shm-usage \
  --user-data-dir=/tmp/tk-probe-profile \
  "http://127.0.0.1:$PORT/temp/tk-probe/index.html" >/dev/null 2>&1 &
BROWSER=$!

wait "$SERVER"
