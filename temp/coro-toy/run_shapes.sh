#!/usr/bin/env bash
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
EMSDK=${EMSDK:-/workspace/emsdk}
LLVM_BIN=${LLVM_BIN:-/workspace/llvm23-release/bin}
OPT=${OPT:-$LLVM_BIN/opt}
LLVM_LINK=${LLVM_LINK:-$LLVM_BIN/llvm-link}
PLUGIN=${PLUGIN:-$HERE/../../tools/fork-pass/forkable_coroutinize.so}
WASM_LD=${WASM_LD:-$EMSDK/upstream/bin/wasm-ld}
BUILD=${BUILD:-$HERE/build-shapes}

rm -rf "$BUILD"
mkdir -p "$BUILD"

source "$EMSDK/emsdk_env.sh" >/dev/null 2>&1

emcc -emit-llvm -c "$HERE/toy_transform.c" -o "$BUILD/toy.bc"
emcc -emit-llvm -c "$HERE/toy_alloc.c" -o "$BUILD/alloc.bc"
emcc -emit-llvm -c "$HERE/shapes.c" -o "$BUILD/shapes.bc"
emcc -emit-llvm -c "$HERE/toy_stub.c" -o "$BUILD/stub.bc"
"$LLVM_LINK" "$BUILD/toy.bc" "$BUILD/alloc.bc" "$BUILD/shapes.bc" "$BUILD/stub.bc" \
  -o "$BUILD/merged.bc"

"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize \
  "$BUILD/merged.bc" -o "$BUILD/transformed.bc"
"$LLVM_BIN/llvm-dis" "$BUILD/transformed.bc" -o "$BUILD/transformed.ll"

awk '/define ptr @two_points.coro\(/,/^}/' "$BUILD/transformed.ll" |
  grep -q 'marker.resume'
awk '/define ptr @in_loop.coro\(/,/^}/' "$BUILD/transformed.ll" |
  grep -q 'marker.resume'
awk '/define ptr @chain.coro\(/,/^}/' "$BUILD/transformed.ll" |
  grep -q '@toy_leaf.coro'
grep -q '@forkable_suspendable_table' "$BUILD/transformed.ll"
if grep -q '@toy_leaf.result\|@toy_leaf.done' "$BUILD/transformed.ll"; then
  echo "FAIL result state still lives in a module global"
  exit 1
fi

"$WASM_LD" --no-entry --export-all "$BUILD/transformed.bc" -o "$BUILD/shapes.wasm"
node "$HERE/check_shapes.mjs" "$BUILD/shapes.wasm"
