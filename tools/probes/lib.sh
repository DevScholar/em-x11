#!/usr/bin/env bash
# Shared helpers for the probe runners.
#
# The probe suites each start a throwaway HTTP server and point headless
# Chrome at it. A fixed port makes two runs on one machine collide, so
# every runner asks the OS for a free one unless PORT is set explicitly.
#
# Port 0 hands the choice to the kernel. Closing the socket before the
# Python server binds leaves a small window where another process can
# take the port, which is acceptable for a local probe and much cheaper
# than threading a bound socket through a shell script.

pick_port() {
  python3 - <<'PY'
import socket

sock = socket.socket()
sock.bind(("127.0.0.1", 0))
print(sock.getsockname()[1])
sock.close()
PY
}

# Creates a throwaway directory for one probe run. It holds the Chrome
# profile and the verdict file, so two instances of the same suite can run
# at once without sharing either. Callers remove it from their EXIT trap.
make_run_dir() {
  mktemp -d "${TMPDIR:-/tmp}/$1.XXXXXX"
}

# EXIT trap shared by the runners. Chrome keeps writing to its profile for
# a moment after the signal, so removal is retried instead of turning a
# passing run into a failure on ENOTEMPTY. The saved status is restored so
# the trap never changes the script's exit code.
cleanup_run() {
  local status=$?
  kill "${SERVER:-}" 2>/dev/null || true
  if [ -n "${BROWSER:-}" ]; then
    kill "$BROWSER" 2>/dev/null || true
    wait "$BROWSER" 2>/dev/null || true
  fi
  local attempt
  for attempt in 1 2 3 4 5; do
    rm -rf "${RUN_DIR:-}" 2>/dev/null && break
    sleep 0.2
  done
  return "$status"
}
