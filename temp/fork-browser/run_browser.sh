#!/usr/bin/env bash
#
# run_browser.sh -- open the fork-hello demo in headless Chrome and check that
# both fork exit codes reach the canvas.
#
# Requires a built demo (cmake --build build --target fork-hello with
# -DEM_X11_FORK_PASS=ON), the default host bundle in build/artifacts/, and vite
# in node_modules. The script starts the dev server itself when nothing answers
# on port 5173 and stops it again on the way out.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
DEMO_JS="$REPO_ROOT/build/artifacts/fork-hello/fork-hello.js"
HOST_JS="$REPO_ROOT/build/artifacts/em-x11-default-host.js"
DEMO_URL="http://127.0.0.1:5173/examples/fork-hello/"

if [ ! -f "$DEMO_JS" ]; then
  printf 'FAIL %s is missing, build the target first\n' "$DEMO_JS"
  exit 1
fi
if [ ! -f "$HOST_JS" ]; then
  printf 'FAIL %s is missing, run vite build -c vite.host.config.ts\n' "$HOST_JS"
  exit 1
fi
if [ ! -x "$REPO_ROOT/node_modules/.bin/vite" ]; then
  printf 'FAIL vite is not installed under node_modules\n'
  exit 1
fi

server_pid=""
if ! curl -fsS -o /dev/null --max-time 2 "$DEMO_URL"; then
  (cd "$REPO_ROOT" && ./node_modules/.bin/vite --host 127.0.0.1 --port 5173 \
      > /tmp/fork-browser-vite.log 2>&1) &
  server_pid=$!
  for _ in $(seq 1 40); do
    if curl -fsS -o /dev/null --max-time 2 "$DEMO_URL"; then
      break
    fi
    sleep 0.5
  done
fi

if ! curl -fsS -o /dev/null --max-time 2 "$DEMO_URL"; then
  printf 'FAIL the dev server never answered %s\n' "$DEMO_URL"
  [ -n "$server_pid" ] && kill "$server_pid" 2>/dev/null || true
  exit 1
fi

status=0
DEMO_URL="$DEMO_URL" node "$REPO_ROOT/temp/fork-browser/check_browser.mjs" || status=$?

if [ -n "$server_pid" ]; then
  kill "$server_pid" 2>/dev/null || true
fi

exit "$status"
