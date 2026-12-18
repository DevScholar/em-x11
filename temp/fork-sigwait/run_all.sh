#!/usr/bin/env bash
#
# run_all.sh -- run every probe script under temp/ and report which ones pass.
#
# Each script builds its own bitcode, runs the fork pass and executes the module
# under node. The toolchain paths come from the environment this sandbox sets:
# the host opt from the LLVM tree the emsdk pins, the plugin built against that
# tree, and the node that ships with the environment cache.
#
# Usage, from the repository root
#   bash temp/fork-sigwait/run_all.sh

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
LOG_DIR="${TMPDIR:-/tmp}/fork-all"
mkdir -p "$LOG_DIR"

export EM_X11_FORK_OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
export EM_X11_NODE="${EM_X11_NODE:-/workspace/env/emsdk/node/22.16.0_64bit/bin/node}"
export LLVM_BIN="${LLVM_BIN:-/workspace/llvm23-release/bin}"
export EMSDK="${EMSDK:-/workspace/env/emsdk}"

passed=0
failed=0
failed_list=""

cd "$REPO_ROOT"
for script in temp/*/run*.sh; do
  name=$(basename "$script" .sh)
  # Some probes share a file name, so the log and the summary name the
  # directory as well.
  key="$(dirname "$script" | sed 's|^temp/||')-$name"
  if [ "$name" = "run_all" ]; then
    continue
  fi
  if timeout 240 bash "$script" > "$LOG_DIR/$key.log" 2>&1; then
    passed=$((passed + 1))
    printf 'PASS %s\n' "$key"
  else
    status=$?
    failed=$((failed + 1))
    failed_list="$failed_list $key"
    printf 'FAIL %s status %d\n' "$key" "$status"
  fi
done

printf 'suite passed %d failed %d\n' "$passed" "$failed"
if [ "$failed" -ne 0 ]; then
  printf 'failed scripts%s\n' "$failed_list"
fi
