#!/usr/bin/env bash
# Build the probes, serve them, run headless Chrome, print the result.
# Exits non-zero when any assertion fails.
#
# The page reports its verdict over HTTP (see serve.py) because virtual
# time does not advance Worker timers, which the Worker suite needs.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
PORT="${PORT:-8799}"
CHROME="${CHROME:-/opt/google/chrome/chrome}"

if ! command -v emcc >/dev/null 2>&1; then
  if [ -n "${EMSDK:-}" ] && [ -f "$EMSDK/emsdk_env.sh" ]; then
    # shellcheck disable=SC1091
    source "$EMSDK/emsdk_env.sh" >/dev/null 2>&1
  fi
fi

bash "$HERE/build.sh"
rm -f "$HERE/result.json"

python3 "$HERE/serve.py" "$PORT" "${PROBE_TIMEOUT:-120}" &
SERVER=$!
trap 'kill "$SERVER" 2>/dev/null || true; kill "${BROWSER:-}" 2>/dev/null || true' EXIT
sleep 1

"$CHROME" \
  --headless=new \
  --no-sandbox \
  --disable-gpu \
  --disable-dev-shm-usage \
  "http://127.0.0.1:$PORT/index.html" >/dev/null 2>&1 &
BROWSER=$!

wait "$SERVER"
