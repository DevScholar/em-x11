#!/usr/bin/env bash
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
EMSDK=${EMSDK:-/workspace/emsdk}
LLVM_BIN=${LLVM_BIN:-/workspace/llvm23-release/bin}
OPT=${OPT:-$LLVM_BIN/opt}
LLVM_LINK=${LLVM_LINK:-$LLVM_BIN/llvm-link}
PLUGIN=${PLUGIN:-$HERE/../../tools/fork-pass/forkable_coroutinize.so}
WASM_LD=${WASM_LD:-$EMSDK/upstream/bin/wasm-ld}
BUILD=${BUILD:-$HERE/build-fork}

rm -rf "$BUILD"
mkdir -p "$BUILD"

source "$EMSDK/emsdk_env.sh" >/dev/null 2>&1

emcc -emit-llvm -c "$HERE/fork_program.c" -o "$BUILD/program.bc"
emcc -emit-llvm -c "$HERE/../../tools/fork-pass/kernel.c" -o "$BUILD/kernel.bc"
"$LLVM_LINK" "$BUILD/program.bc" "$BUILD/kernel.bc" -o "$BUILD/merged.bc"

"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize \
  "$BUILD/merged.bc" -o "$BUILD/transformed.bc"
"$LLVM_BIN/llvm-dis" "$BUILD/transformed.bc" -o "$BUILD/transformed.ll"

if grep -q 'call.*@microkernel_fork(' "$BUILD/transformed.ll"; then
  echo "FAIL a fork call survived the transform"
  exit 1
fi
grep -q 'define ptr @forkable_frame_promise' "$BUILD/transformed.ll"
grep -q 'define void @forkable_frame_resume' "$BUILD/transformed.ll"
grep -q 'call void @microkernel_request_fork' "$BUILD/transformed.ll"
grep -q 'call i32 @microkernel_fork_result' "$BUILD/transformed.ll"
grep -q 'call void @microkernel_register_frame' "$BUILD/transformed.ll"
grep -q '@process_counter = internal global i32 5, section "microkernel_private"' "$BUILD/transformed.ll"
grep -q '@microkernel_state_private_regions = constant ptr @forkable.private.regions' "$BUILD/transformed.ll"
grep -q 'ptr @process_counter, i32 4' "$BUILD/transformed.ll"

"$WASM_LD" --no-entry --export-all "$BUILD/transformed.bc" -o "$BUILD/fork.wasm"
node "$HERE/check_fork.mjs" "$BUILD/fork.wasm"
