#!/usr/bin/env bash
#
# run_helper.sh -- a suspendable helper that takes arguments and forks.
#
# The pass turns both functions into coroutines and rewrites the helper call as
# a child frame. The helper forks while its ramp is still the frame the caller
# waits on, which used to skip the child frame push because a fork was pending.
# The kernel now pushes the frame before the fork copy, so both processes carry
# it and the caller sees the returned value and the write through the pointer.
# The result is 21 * 100 + 1 = 2101.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-helper-args"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-helper-args/helper.c" -o helper.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-helper-args/host.c" -o host.bc
emcc -emit-llvm -c "$KERNEL" -o kernel.bc
"$LLVM_LINK" helper.bc host.bc kernel.bc -o merged.bc
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize merged.bc \
  -o transformed.bc
"$LLVM_DIS" transformed.bc -o transformed.ll

if ! grep -q "call ptr @helper_fork.coro" transformed.ll; then
  echo "FAIL the helper call is not a child frame"
  exit 1
fi
echo "PASS the helper call became a child frame"

printf '{"type":"module"}\n' > package.json
emcc transformed.bc -o helper.mjs

cat > run.mjs <<'MODULE'
import factory from './helper.mjs';
await factory();
MODULE

output=$("$NODE" run.mjs)
echo "$output"
case "$output" in
  *"helper parent 2101"*) : ;;
  *) echo "FAIL expected helper parent 2101"; exit 1 ;;
esac
echo "PASS the helper forked inside itself and the caller used the result"
