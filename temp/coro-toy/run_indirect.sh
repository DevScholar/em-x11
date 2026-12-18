#!/usr/bin/env bash
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
EMSDK=${EMSDK:-/workspace/emsdk}
LLVM_BIN=${LLVM_BIN:-/workspace/llvm23-release/bin}
OPT=${OPT:-$LLVM_BIN/opt}
LLVM_LINK=${LLVM_LINK:-$LLVM_BIN/llvm-link}
PLUGIN=${PLUGIN:-$HERE/../../tools/fork-pass/forkable_coroutinize.so}
WASM_LD=${WASM_LD:-$EMSDK/upstream/bin/wasm-ld}
BUILD=${BUILD:-$HERE/build-indirect}

rm -rf "$BUILD"
mkdir -p "$BUILD"

source "$EMSDK/emsdk_env.sh" >/dev/null 2>&1

emcc -emit-llvm -c "$HERE/indirect.c" -o "$BUILD/indirect.bc"
emcc -emit-llvm -c "$HERE/toy_alloc.c" -o "$BUILD/alloc.bc"
"$LLVM_LINK" "$BUILD/indirect.bc" "$BUILD/alloc.bc" -o "$BUILD/merged.bc"

echo "step 1: strict mode must reject the indirect site"
set +e
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize \
  "$BUILD/merged.bc" -o "$BUILD/strict.bc" > "$BUILD/strict.log" 2>&1
STRICT_STATUS=$?
set -e
cat "$BUILD/strict.log" | head -4
if [ "$STRICT_STATUS" -eq 0 ]; then
  echo "FAIL strict mode accepted an indirect call to a suspendable function"
  exit 1
fi
grep -q 'indirect call may reach suspendable' "$BUILD/strict.log"

echo "step 2: bounded mode must build and run"
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize-bounded \
  "$BUILD/merged.bc" -o "$BUILD/bounded.bc"
"$LLVM_BIN/llvm-dis" "$BUILD/bounded.bc" -o "$BUILD/bounded.ll"
grep -q '@forkable_suspendable_table' "$BUILD/bounded.ll"
grep -q '@forkable_suspendable_flags' "$BUILD/bounded.ll"

"$WASM_LD" --no-entry --export-all "$BUILD/bounded.bc" -o "$BUILD/indirect.wasm"
node "$HERE/check_indirect.mjs" "$BUILD/indirect.wasm"
