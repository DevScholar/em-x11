#!/usr/bin/env bash
# Run the tcldide application-path probe headless.
#
# Covers createEmX11 + child_process.spawn inside a Worker, which is the
# launch path apps/tcldide/src/runtime/launch-tk.ts uses.
#
# The probe bundle is rebuilt here whenever the API sources or the probe
# entry are newer, so no manual Vite step is needed. The runtime itself
# still has to exist under apps/tcldide/build/artifacts.
#
# Chrome runs on real time and reports over HTTP, same as the other
# probes, because virtual time does not drive wasm timers reliably.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
# shellcheck disable=SC1091
source "$HERE/../lib.sh"
PORT="${PORT:-$(pick_port)}"
RUN_DIR="$(make_run_dir tk-probe-child)"
PROFILE="$RUN_DIR/chrome-profile"
RESULT_FILE="$RUN_DIR/result.json"
CHROME="${CHROME:-/opt/google/chrome/chrome}"

if [ ! -x "$CHROME" ]; then
  echo "chrome not found at $CHROME (override with CHROME=...)" >&2
  exit 1
fi
if ! command -v node >/dev/null 2>&1; then
  echo "node not found; the probe bundle and host check need it" >&2
  exit 1
fi

node "$HERE/artifacts.mjs" --build app

# Same gate as run.sh. The application path builds its Host through
# createEmX11 rather than the pre-js, but the wasm still carries the
# inlined bundle and the two must describe the same code.
node "$HERE/artifacts.mjs" --check host

rm -f "$HERE/result-child.json"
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
  "http://127.0.0.1:$PORT/tools/probes/tk/child-process.html" >/dev/null 2>&1 &
BROWSER=$!

wait "$SERVER"
cp "$RESULT_FILE" "$HERE/result-child.json"
