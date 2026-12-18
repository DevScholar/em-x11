#!/usr/bin/env bash
# Build the probes, serve them, run headless Chrome, print the result.
# Exits non-zero when any assertion fails.
#
# The page reports its verdict over HTTP (see serve.py) because virtual
# time does not advance Worker timers, which the Worker suite needs.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
# shellcheck disable=SC1091
source "$HERE/../lib.sh"
PORT="${PORT:-$(pick_port)}"
RUN_DIR="$(make_run_dir wait-probe)"
PROFILE="$RUN_DIR/chrome-profile"
RESULT_FILE="$RUN_DIR/result.json"
CHROME="${CHROME:-/opt/google/chrome/chrome}"

if ! command -v emcc >/dev/null 2>&1; then
  if [ -n "${EMSDK:-}" ] && [ -f "$EMSDK/emsdk_env.sh" ]; then
    # shellcheck disable=SC1091
    source "$EMSDK/emsdk_env.sh" >/dev/null 2>&1
  fi
fi

bash "$HERE/build.sh"
rm -f "$HERE/result.json"

PROBE_RESULT="$RESULT_FILE" python3 "$HERE/serve.py" "$PORT" "${PROBE_TIMEOUT:-120}" &
SERVER=$!
trap cleanup_run EXIT
sleep 1

"$CHROME" \
  --headless=new \
  --no-sandbox \
  --disable-gpu \
  --disable-dev-shm-usage \
  --user-data-dir="$PROFILE" \
  "http://127.0.0.1:$PORT/index.html" >/dev/null 2>&1 &
BROWSER=$!

wait "$SERVER"
cp "$RESULT_FILE" "$HERE/result.json"
