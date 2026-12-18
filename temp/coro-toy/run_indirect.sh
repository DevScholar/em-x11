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

echo "step 1: strict mode must build the dispatch over the candidate table"
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize \
  "$BUILD/merged.bc" -o "$BUILD/transformed.bc" > "$BUILD/transformed.log" 2>&1
"$LLVM_BIN/llvm-dis" "$BUILD/transformed.bc" -o "$BUILD/transformed.ll"
grep -q '@table_leaf.coro' "$BUILD/transformed.ll"
grep -q '@table_leaf' "$BUILD/transformed.ll"
grep -q '@table_plain' "$BUILD/transformed.ll"
if grep -q 'bounded ' "$BUILD/transformed.log"; then
  echo "FAIL strict mode left the indirect site bounded"
  exit 1
fi
grep -q '@forkable_suspendable_table' "$BUILD/transformed.ll"
grep -q '@forkable_suspendable_flags' "$BUILD/transformed.ll"

echo "step 2: the strict module must run both targets"
"$WASM_LD" --no-entry --export-all "$BUILD/transformed.bc" -o "$BUILD/indirect.wasm"
node "$HERE/check_indirect.mjs" "$BUILD/indirect.wasm"
