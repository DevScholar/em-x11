#!/usr/bin/env bash
# One entry point for the event-loop probes.
#
# Suites:
#   host  tools/probes/tk/run.sh        default Host, page and Worker
#   app   tools/probes/tk/run-child.sh  createEmX11 plus child_process.spawn
#   wait  tools/probes/wait/run.sh      wait-core unit suite, no browser
#   base  tools/probes/base/run.sh      Tcl-only runtime on its own
#   screen tools/probes/screen/run.sh   resize protocol and twm + Tk drag
#
# Usage: bash tools/probes/run-all.sh [host] [app] [wait] [base] [screen]
#
# No arguments runs all four. Every requested suite runs even when an
# earlier one fails, and the summary at the end reports the check count
# from each suite's JSON verdict. The exit code is 1 when any suite
# failed, 2 for an unknown suite name.
#
# Every suite picks a free port through lib.sh unless PORT is already set,
# and the suites run one at a time, so a single invocation never fights
# itself for a port and two invocations on one machine do not collide.

set -uo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"

# Emscripten is only needed by the wait suite, but sourcing it once here
# keeps every suite from repeating the lookup. An explicit EMSDK wins.
if [ -z "${EMSDK:-}" ] && [ -f "$ROOT/../.toolchain/emsdk/emsdk_env.sh" ]; then
  EMSDK="$ROOT/../.toolchain/emsdk"
fi
if [ -n "${EMSDK:-}" ] && [ -f "$EMSDK/emsdk_env.sh" ]; then
  # shellcheck disable=SC1091
  source "$EMSDK/emsdk_env.sh" >/dev/null 2>&1 || true
fi

NAMES=()
CODES=()
VERDICTS=()

# Pull "20/20" out of the JSON each suite posts. A suite that fails before
# reporting leaves no file, and the count then reads n/a instead of
# borrowing a stale verdict from an earlier run.
count_of() {
  local file="$1"
  python3 - "$file" <<'PY'
import json
import re
import sys

try:
    with open(sys.argv[1]) as handle:
        summary = json.load(handle).get('summary', '')
except Exception:
    print('n/a')
    raise SystemExit

match = re.search(r'(\d+/\d+)', summary)
print(match.group(1) if match else 'n/a')
PY
}

run_suite() {
  local name="$1"
  local script="$2"
  local verdict="$3"
  echo "===== ${name} ====="
  bash "$script"
  local code=$?
  NAMES+=("$name")
  CODES+=("$code")
  VERDICTS+=("$(count_of "$verdict")")
}

requested=("$@")
if [ ${#requested[@]} -eq 0 ]; then
  requested=(host app wait base screen)
fi

for suite in "${requested[@]}"; do
  case "$suite" in
    host) run_suite host "$ROOT/tools/probes/tk/run.sh" "$ROOT/tools/probes/tk/result.json" ;;
    app)  run_suite app  "$ROOT/tools/probes/tk/run-child.sh" "$ROOT/tools/probes/tk/result-child.json" ;;
    wait) run_suite wait "$ROOT/tools/probes/wait/run.sh" "$ROOT/tools/probes/wait/result.json" ;;
    base) run_suite base "$ROOT/tools/probes/base/run.sh" "$ROOT/tools/probes/base/result.json" ;;
    screen) run_suite screen "$ROOT/tools/probes/screen/run.sh" "$ROOT/tools/probes/screen/result.json" ;;
    *)
      echo "unknown suite: $suite (expected host, app, wait, base or screen)" >&2
      exit 2
      ;;
  esac
done

echo "===== summary ====="
failed=0
for index in "${!NAMES[@]}"; do
  if [ "${CODES[${index}]}" -eq 0 ]; then
    printf 'PASS %-5s %s checks\n' "${NAMES[${index}]}" "${VERDICTS[${index}]}"
  else
    printf 'FAIL %-5s %s checks, exit %s\n' \
      "${NAMES[${index}]}" "${VERDICTS[${index}]}" "${CODES[${index}]}"
    failed=1
  fi
done

exit "$failed"
