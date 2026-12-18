#!/usr/bin/env bash
#
# run_nested.sh -- two child frames created during one resume.
#
# The root calls middle, and middle calls leaf before its own first suspend, so
# the resume that creates middle creates leaf as well. The kernel has to put the
# pending child on top before it resumes the caller, or middle continues with the
# default result of a leaf that never ran.
#
# The leaf returns 21 and writes 1 through the pointer, middle passes the value
# up, and the root returns 21 * 100 + 1 = 2101.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-nested-helper"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-nested-helper/nested.c" -o nested.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-nested-helper/host.c" -o host.bc
emcc -emit-llvm -c "$KERNEL" -o kernel.bc
"$LLVM_LINK" nested.bc host.bc kernel.bc -o merged.bc
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize merged.bc \
  -o transformed.bc
"$LLVM_DIS" transformed.bc -o transformed.ll

for callee in middle leaf; do
  if ! grep -q "call ptr @$callee.coro" transformed.ll; then
    echo "FAIL the call to $callee is not a child frame"
    exit 1
  fi
done
echo "PASS both nested calls became child frames"

printf '{"type":"module"}\n' > package.json
emcc transformed.bc -o nested.mjs

cat > run.mjs <<'MODULE'
import factory from './nested.mjs';
await factory();
MODULE

output=$("$NODE" run.mjs)
echo "$output"
case "$output" in
  *"nested parent 2101"*) : ;;
  *) echo "FAIL expected nested parent 2101"; exit 1 ;;
esac
echo "PASS the pending child ran before its caller and the nested result arrived"
