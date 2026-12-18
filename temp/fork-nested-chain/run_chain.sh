#!/usr/bin/env bash
#
# run_nested.sh -- two child frames created during one resume.
#
# The root calls upper, upper calls middle and middle calls leaf, each after its
# own first suspend, so every frame is parked on the one below it when that one
# appears. The pending child push covers any depth, and the trace of the four
# results shows each frame reading the value its child returned.
#
# The leaf gets 12 and returns 13, the middle frames return 14 and 15, and the
# root returns 15 * 100 + 1 = 1501.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-nested-chain"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-nested-chain/chain.c" -o chain.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-nested-chain/host.c" -o host.bc
emcc -emit-llvm -c "$KERNEL" -o kernel.bc
"$LLVM_LINK" chain.bc host.bc kernel.bc -o merged.bc
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize merged.bc \
  -o transformed.bc
"$LLVM_DIS" transformed.bc -o transformed.ll

for callee in upper middle leaf; do
  if ! grep -q "call ptr @$callee.coro" transformed.ll; then
    echo "FAIL the call to $callee is not a child frame"
    exit 1
  fi
done
echo "PASS all three nested calls became child frames"

printf '{"type":"module"}\n' > package.json
emcc transformed.bc -o chain.mjs

cat > run.mjs <<'MODULE'
import factory from './chain.mjs';
await factory();
MODULE

output=$("$NODE" run.mjs)
echo "$output"
case "$output" in
  *"chain parent 1501"*) : ;;
  *) echo "FAIL expected chain parent 1501"; exit 1 ;;
esac
echo "PASS every pending child ran before its caller in a four frame chain"
