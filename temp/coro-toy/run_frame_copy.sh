#!/usr/bin/env bash
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
EMSDK=${EMSDK:-/workspace/emsdk}
LLVM_BIN=${LLVM_BIN:-/workspace/llvm23-release/bin}
OPT=${OPT:-$LLVM_BIN/opt}
LLVM_LINK=${LLVM_LINK:-$LLVM_BIN/llvm-link}
PLUGIN=${PLUGIN:-$HERE/../../tools/fork-pass/forkable_coroutinize.so}
WASM_LD=${WASM_LD:-$EMSDK/upstream/bin/wasm-ld}
BUILD=${BUILD:-$HERE/build-frame-copy}

rm -rf "$BUILD"
mkdir -p "$BUILD"

source "$EMSDK/emsdk_env.sh" >/dev/null 2>&1

emcc -emit-llvm -c "$HERE/toy_transform.c" -o "$BUILD/toy.bc"
emcc -emit-llvm -c "$HERE/toy_alloc.c" -o "$BUILD/alloc.bc"
emcc -emit-llvm -c "$HERE/frame_copy.c" -o "$BUILD/frame_copy.bc"
"$LLVM_LINK" "$BUILD/toy.bc" "$BUILD/alloc.bc" "$BUILD/frame_copy.bc" \
  -o "$BUILD/merged.bc"

"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize \
  "$BUILD/merged.bc" -o "$BUILD/transformed.bc"
"$LLVM_BIN/llvm-dis" "$BUILD/transformed.bc" -o "$BUILD/transformed.ll"
"$WASM_LD" --no-entry --export-all "$BUILD/transformed.bc" -o "$BUILD/frame_copy.wasm"

node "$HERE/check_frame_copy.mjs" "$BUILD/frame_copy.wasm"
