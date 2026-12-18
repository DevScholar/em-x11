#!/usr/bin/env bash
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
EMSDK=${EMSDK:-/workspace/emsdk}
LLVM=$(dirname "$(command -v "${OPT:-$EMSDK/upstream/bin/opt}" 2>/dev/null || echo "$EMSDK/upstream/bin/opt")")
LLVM_BIN=${LLVM_BIN:-/workspace/llvm23-release/bin}
OPT=${OPT:-$LLVM_BIN/opt}
LLVM_LINK=${LLVM_LINK:-$LLVM_BIN/llvm-link}
LLVM_DIS=${LLVM_DIS:-$LLVM_BIN/llvm-dis}
PLUGIN=${PLUGIN:-$HERE/forkable_link_pass.so}
BUILD=${BUILD:-$HERE/build}

# The release lld from LLVM 23.1.0 links against libicu 70, which this host
# does not ship. The Emscripten wasm-ld is the same major version and accepts
# the textual IR that opt produces, so it stays in the pipeline.
WASM_LD=${WASM_LD:-$EMSDK/upstream/bin/wasm-ld}

rm -rf "$BUILD"
mkdir -p "$BUILD"

source "$EMSDK/emsdk_env.sh" >/dev/null 2>&1

echo "step 1: compile each translation unit to bitcode"
emcc -emit-llvm -c "$HERE/alpha.c" -o "$BUILD/alpha.bc"
emcc -emit-llvm -c "$HERE/beta.c" -o "$BUILD/beta.bc"

echo "step 2: merge the bitcode"
"$LLVM_LINK" "$BUILD/alpha.bc" "$BUILD/beta.bc" -o "$BUILD/merged.bc"

echo "step 3: run the whole-module pass over the merged module"
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-rewrite \
  "$BUILD/merged.bc" -o "$BUILD/rewritten.ll"

echo "step 4: link the rewritten module to wasm"
"$WASM_LD" --no-entry --export-all "$BUILD/rewritten.ll" -o "$BUILD/final.wasm"

echo "step 5: run the wasm in node"
node "$HERE/check.mjs" "$BUILD/final.wasm"
