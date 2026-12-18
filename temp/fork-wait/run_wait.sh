#!/usr/bin/env bash
#
# run_wait.sh -- waitpid and exit status reaping.
#
# Builds the three orders into one module, runs the pass, links and drives the
# result in Node. The checks are that a parent that waits first blocks and is
# woken by the child exit, that a parent that waits after the exit reaps at
# once, that two children are reaped by pid, and that a reaped slot reports
# nothing afterwards because it was recycled.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-wait"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-wait/wait.c" -o wait.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-wait/host.c" -o host.bc
emcc -emit-llvm -c "$KERNEL" -o kernel.bc
"$LLVM_LINK" wait.bc host.bc kernel.bc -o merged.bc
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize merged.bc -o transformed.bc
"$LLVM_DIS" transformed.bc -o transformed.ll

for name in order_wait_first order_child_first order_two_children parallel_parents nohang_then_block slot_reuse; do
  grep -q "define ptr @$name.coro" transformed.ll \
    || { echo "FAIL $name was not turned into a coroutine"; exit 1; }
  body=$(awk "/^define.*@$name[.]coro[(]/,/^}/" transformed.ll)
  case "$body" in
    *"@forkable_kernel_request_wait"*) : ;;
    *) echo "FAIL $name lost its wait request"; exit 1 ;;
  esac
done
echo "PASS every waiting function kept a frame and a wait request"

printf '{"type":"module"}\n' > package.json
emcc transformed.bc -o wait.mjs

cat > run.mjs <<'EOF'
import factory from './wait.mjs';
await factory();
EOF

output=$("$NODE" run.mjs)
echo "$output"

for expected in "wait first parent 25 reaped -1 blocked 1" \
                "child first parent 26 reaped -1 blocked 0" \
                "two children parent 197 reaped -1 -1 blocked 1" \
                "parallel parents parent 1254" \
                "nohang then block parent 126" \
                "slot reuse parent 1198"; do
  case "$output" in
    *"$expected"*) : ;;
    *) echo "FAIL missing output line: $expected"; exit 1 ;;
  esac
done
echo "PASS waitpid blocked, woke, reaped and recycled the slots"
