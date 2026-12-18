#!/usr/bin/env bash
#
# run_chain.sh -- a plain C caller of a plain C callee whose ramp does not
# suspend before the call.
#
# prog_chain calls middle, middle calls inner, and inner is the only function
# that reaches fork. No file carries a suspend marker. The value has to travel
# back through both callers, so the run returns 7 * 10 + 1 = 71.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-callee-chain"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-callee-chain/chain.c" -o chain.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-callee-chain/host.c" -o host.bc
emcc -emit-llvm -c "$KERNEL" -o kernel.bc
"$LLVM_LINK" chain.bc host.bc kernel.bc -o merged.bc
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize merged.bc \
  -o transformed.bc
"$LLVM_DIS" transformed.bc -o transformed.ll

if ! grep -q "@forkable_kernel_request_fork" transformed.ll; then
  echo "FAIL the fork call was not lowered"
  exit 1
fi
if ! grep -q "call ptr @middle.coro" transformed.ll; then
  echo "FAIL the middle call is not a child frame"
  exit 1
fi
echo "PASS the chain lowered from the libc calls alone"

printf '{"type":"module"}\n' > package.json
emcc transformed.bc -o chain.mjs

cat > run.mjs <<'MODULE'
import factory from './chain.mjs';
await factory();
MODULE

output=$("$NODE" run.mjs)
echo "$output"
case "$output" in
  *"chain parent 71"*) : ;;
  *) echo "FAIL expected chain parent 71"; exit 1 ;;
esac
echo "PASS the value travelled back through both plain C callers"
