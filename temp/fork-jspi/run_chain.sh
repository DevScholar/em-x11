#!/usr/bin/env bash
#
# run_chain.sh -- both suspension mechanisms in one call chain.
#
# One frame function forks and then parks through a JSPI leaf, another parks
# through the same leaf and forks afterwards. The checks are that both
# functions keep their coroutine frame, that the JSPI leaf stays untouched, that
# the two processes return with the expected codes in both orders, and that the
# reverse direction, a JSPI function that would need a frame, stops the pass.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-jspi-chain"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-jspi/chain.c" -o chain.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-jspi/host_chain.c" -o host.bc
emcc -emit-llvm -c "$KERNEL" -o kernel.bc
"$LLVM_LINK" chain.bc host.bc kernel.bc -o merged.bc
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize merged.bc -o transformed.bc
"$LLVM_DIS" transformed.bc -o transformed.ll

for name in fork_then_jspi jspi_then_fork; do
  grep -q "define ptr @$name.coro" transformed.ll \
    || { echo "FAIL $name was not turned into a coroutine"; exit 1; }
  body=$(awk "/^define.*@$name[.]coro[(]/,/^}/" transformed.ll)
  case "$body" in
    *"call i32 @jspi_pause"*) : ;;
    *) echo "FAIL $name lost the JSPI call in its chain"; exit 1 ;;
  esac
done
echo "PASS both chain functions kept a frame and their JSPI call"

jspi_body=$(awk '/^define.*@jspi_pause\(/,/^}/' transformed.ll)
case "$jspi_body" in
  *coro.*) echo "FAIL the JSPI leaf picked up coroutine intrinsics"; exit 1 ;;
esac
case "$jspi_body" in
  *emscripten_sleep*) : ;;
  *) echo "FAIL the JSPI leaf lost its suspending call"; exit 1 ;;
esac
echo "PASS the JSPI leaf stayed a plain suspending function"

printf '{"type":"module"}\n' > package.json
emcc transformed.bc -sJSPI=1 -o chain.mjs

cat > run.mjs <<'EOF'
import factory from './chain.mjs';
await factory();
EOF

output=$("$NODE" --experimental-wasm-jspi run.mjs)
echo "$output"

for expected in "fork then jspi parent 13 child 12" "jspi then fork parent 25 child 24"; do
  case "$output" in
    *"$expected"*) : ;;
    *) echo "FAIL missing output line: $expected"; exit 1 ;;
  esac
done
echo "PASS a fork and a JSPI park ran in one chain in both orders"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-jspi/reverse.c" -o reverse.bc
if "$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize reverse.bc -o /dev/null 2> reverse.err; then
  echo "FAIL the pass accepted a JSPI function that needs a copied frame"
  exit 1
fi
grep -q "would need a copied frame" reverse.err \
  || { echo "FAIL the stop reason did not name the missing frame"; cat reverse.err; exit 1; }
echo "PASS a JSPI function over a suspendable callee stops the pass"
