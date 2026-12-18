#!/usr/bin/env bash
#
# run_child_result.sh -- a forked child returns the result of a suspendable
# helper function.
#
# Two cases. The first forks once and the child returns `child_writes()`, which
# writes three bytes and returns 123. The parent reads the bytes and reaps, so
# it returns 3 * 100 + 2 * 10 + 123 = 443. The second forks twice and each child
# returns its helper, packing 2, 200 and 105 into 40100.
#
# Before the fix both cases exited zero without running the helper: the kernel
# completed the write request stored in the process entry and pushed the process
# again, so the parent frame resumed and read a child promise that had never
# run. The child frame is now pushed on top of the shadow stack in the same turn
# that creates it.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-helper-return"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$KERNEL" -o kernel.bc

build_module() {
  local source="$1"
  local host="$2"
  local name="$3"
  emcc -emit-llvm -c "$REPO_ROOT/temp/fork-helper-return/$source" -o "$name.bc"
  emcc -emit-llvm -c "$REPO_ROOT/temp/fork-helper-return/$host" -o "$name-host.bc"
  "$LLVM_LINK" "$name.bc" "$name-host.bc" kernel.bc -o "$name-merged.bc"
  "$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize \
    "$name-merged.bc" -o "$name-transformed.bc"
  "$LLVM_DIS" "$name-transformed.bc" -o "$name-transformed.ll"
}

build_module helper.c helper_host.c helper
build_module chain.c chain_host.c chain

grep -q "define ptr @child_writes.coro" helper-transformed.ll \
  || { echo "FAIL child_writes was not turned into a coroutine"; exit 1; }
grep -q "call ptr @child_writes.coro" helper-transformed.ll \
  || { echo "FAIL the child did not call the helper as a frame"; exit 1; }
echo "PASS the helper became a child frame"

printf '{"type":"module"}\n' > package.json
emcc helper-transformed.bc -o helper.mjs
emcc chain-transformed.bc -o chain.mjs

cat > run.mjs <<'EOF'
import helper from './helper.mjs';
import chain from './chain.mjs';
await helper();
await chain();
EOF

output=$("$NODE" run.mjs)
echo "$output"
case "$output" in
  *"helper parent 443"*) : ;;
  *) echo "FAIL expected helper parent 443"; exit 1 ;;
esac
echo "PASS the child ran the helper and the parent read the result"
case "$output" in
  *"chain parent 40100"*) : ;;
  *) echo "FAIL expected chain parent 40100"; exit 1 ;;
esac
echo "PASS two children returned their helper results"
