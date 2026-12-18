#!/usr/bin/env bash
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
EMSDK=${EMSDK:-/workspace/emsdk}
LLVM_BIN=${LLVM_BIN:-/workspace/llvm23-release/bin}
OPT=${OPT:-$LLVM_BIN/opt}
LLVM_LINK=${LLVM_LINK:-$LLVM_BIN/llvm-link}
PLUGIN=${PLUGIN:-$HERE/../../tools/fork-pass/forkable_coroutinize.so}
WASM_LD=${WASM_LD:-$EMSDK/upstream/bin/wasm-ld}
BUILD=${BUILD:-$HERE/build}

rm -rf "$BUILD"
mkdir -p "$BUILD"

source "$EMSDK/emsdk_env.sh" >/dev/null 2>&1

echo "step 1: compile the two plain C files to bitcode"
emcc -emit-llvm -c "$HERE/toy_transform.c" -o "$BUILD/toy.bc"
emcc -emit-llvm -c "$HERE/toy_alloc.c" -o "$BUILD/alloc.bc"

echo "step 2: merge the bitcode"
"$LLVM_LINK" "$BUILD/toy.bc" "$BUILD/alloc.bc" -o "$BUILD/merged.bc"

echo "step 3: run the coroutine transform over the merged module"
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize \
  "$BUILD/merged.bc" -o "$BUILD/transformed.bc"
"$LLVM_BIN/llvm-dis" "$BUILD/transformed.bc" -o "$BUILD/transformed.ll"

echo "step 4: link the transformed module to wasm"
"$WASM_LD" --no-entry --export-all "$BUILD/transformed.bc" -o "$BUILD/toy.wasm"

echo "step 5: run the wasm in node"
node "$HERE/check_transform.mjs" "$BUILD/toy.wasm"

echo "step 6: link the same transformed module through emcc and run it"
emcc "$BUILD/transformed.bc" -sSTANDALONE_WASM -sEXPORTED_FUNCTIONS=_toy_entry \
  --no-entry -O1 -o "$BUILD/toy_emcc.wasm"
node -e '
const fs = require("node:fs");
WebAssembly.instantiate(fs.readFileSync(process.argv[1]), {}).then(({ instance }) => {
  const value = instance.exports.toy_entry(20);
  console.log(`emcc linked toy_entry(20) = ${value}`);
  if (value !== 63) {
    console.error("FAIL emcc linked build");
    process.exit(1);
  }
  console.log("PASS the transformed module links through the stock emcc driver");
});
' "$BUILD/toy_emcc.wasm"
