#!/usr/bin/env bash
#
# run_coexist.sh -- fork frames and JSPI in one module.
#
# Builds coexist.c, host.c and the fork kernel into one bitcode module, runs the
# pass over it, then links the result with -sJSPI=1 and drives it in Node. The
# checks are that the fork function turned into a coroutine, that the JSPI
# function kept its suspending call and gained no coroutine, and that a function
# asking for both mechanisms stops the pass.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-jspi"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-jspi/coexist.c" -o coexist.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-jspi/host.c" -o host.bc
emcc -emit-llvm -c "$KERNEL" -o kernel.bc
"$LLVM_LINK" coexist.bc host.bc kernel.bc -o merged.bc
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize merged.bc -o transformed.bc
"$LLVM_DIS" transformed.bc -o transformed.ll

grep -q "define ptr @process_main.coro" transformed.ll \
  || { echo "FAIL process_main was not turned into a coroutine"; exit 1; }
grep -q "coro.begin" transformed.ll \
  || { echo "FAIL the module has no coroutine frame"; exit 1; }

jspi_body=$(awk '/^define.*@jspi_count\(/,/^}/' transformed.ll)
case "$jspi_body" in
  *coro.*) echo "FAIL jspi_count picked up coroutine intrinsics"; exit 1 ;;
esac
case "$jspi_body" in
  *emscripten_sleep*) : ;;
  *) echo "FAIL jspi_count lost its suspending call"; exit 1 ;;
esac
echo "PASS only the fork function became a coroutine"

printf '{"type":"module"}\n' > package.json
emcc transformed.bc -sJSPI=1 -o coexist.mjs

cat > run.mjs <<'EOF'
import factory from './coexist.mjs';
await factory();
EOF

output=$("$NODE" --experimental-wasm-jspi run.mjs)
echo "$output"

for expected in "jspi before fork 5" "fork parent 12 child 11" "jspi after fork 23"; do
  case "$output" in
    *"$expected"*) : ;;
    *) echo "FAIL missing output line: $expected"; exit 1 ;;
  esac
done
echo "PASS frame suspension and JSPI ran in one instance"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-jspi/mixed.c" -o mixed.bc
if "$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize mixed.bc -o /dev/null 2> mixed.err; then
  echo "FAIL the pass accepted a function with both mechanisms"
  exit 1
fi
grep -q "mixes frame suspension with JSPI" mixed.err \
  || { echo "FAIL the stop reason did not name the mixed mechanism"; cat mixed.err; exit 1; }
echo "PASS a function with both mechanisms stops the pass"
