#!/usr/bin/env bash
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
EMSDK=${EMSDK:-/workspace/emsdk}
LLVM_BIN=${LLVM_BIN:-/workspace/llvm23-release/bin}
OPT=${OPT:-$LLVM_BIN/opt}
LLVM_LINK=${LLVM_LINK:-$LLVM_BIN/llvm-link}
PLUGIN=${PLUGIN:-$HERE/../../tools/fork-pass/forkable_coroutinize.so}
BUILD=${BUILD:-$HERE/build-fork-libc}

rm -rf "$BUILD"
mkdir -p "$BUILD"

source "$EMSDK/emsdk_env.sh" >/dev/null 2>&1

emcc -emit-llvm -c "$HERE/fork_libc.c" -o "$BUILD/program.bc"
emcc -emit-llvm -c "$HERE/../../tools/fork-pass/kernel.c" -o "$BUILD/kernel.bc"
"$LLVM_LINK" "$BUILD/program.bc" "$BUILD/kernel.bc" -o "$BUILD/merged.bc"

# A libc call stays external in the bitcode, so wasm-ld rejects the transform
# with undefined symbol strlen. The final link goes through emcc, which brings
# libc in afterwards and never sees the suspend points.
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize \
  "$BUILD/merged.bc" -o "$BUILD/transformed.bc"
"$LLVM_BIN/llvm-dis" "$BUILD/transformed.bc" -o "$BUILD/transformed.ll"

if grep -q 'call.*@microkernel_fork(' "$BUILD/transformed.ll"; then
  echo "FAIL a fork call survived the transform"
  exit 1
fi
grep -q 'call i32 @strlen' "$BUILD/transformed.ll"
grep -q '@process_counter = internal global i32 0, section "microkernel_private"' "$BUILD/transformed.ll"

emcc "$BUILD/transformed.bc" -o "$BUILD/fork-libc.wasm" --no-entry \
  -sSTANDALONE_WASM=1 -O0 -Wl,--export-all
node "$HERE/check_fork_libc.mjs" "$BUILD/fork-libc.wasm"
