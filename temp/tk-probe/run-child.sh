#!/usr/bin/env bash
# Run the tcldide application-path probe headless.
#
# Covers createEmX11 + child_process.spawn inside a Worker, which is the
# launch path apps/tcldide/src/runtime/launch-tk.ts uses. Build order:
#
#   node node_modules/vite/bin/vite.js build -c vite.host.config.ts
#   cd apps/tcldide && cmake --build build -j
#   node node_modules/vite/bin/vite.js build -c temp/tk-probe/vite.app.config.ts
#
# Chrome runs on real time and reports over HTTP, same as the other
# probes, because virtual time does not drive wasm timers reliably.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
PORT="${PORT:-8802}"
CHROME="${CHROME:-/opt/google/chrome/chrome}"
BUNDLE="$HERE/app-build/app-path.js"

if [ ! -f "$BUNDLE" ]; then
  echo "missing $BUNDLE -- build it with -c temp/tk-probe/vite.app.config.ts" >&2
  exit 1
fi
if [ ! -x "$CHROME" ]; then
  echo "chrome not found at $CHROME (override with CHROME=...)" >&2
  exit 1
fi

rm -f "$HERE/result-child.json"
PROBE_RESULT=result-child.json python3 "$HERE/serve.py" "$PORT" "${PROBE_TIMEOUT:-240}" &
SERVER=$!
trap 'kill "$SERVER" 2>/dev/null || true; kill "${BROWSER:-}" 2>/dev/null || true' EXIT
sleep 1

"$CHROME" \
  --headless=new \
  --no-sandbox \
  --disable-gpu \
  --disable-dev-shm-usage \
  --user-data-dir=/tmp/tk-probe-child-profile \
  "http://127.0.0.1:$PORT/temp/tk-probe/child-process.html" >/dev/null 2>&1 &
BROWSER=$!

wait "$SERVER"
