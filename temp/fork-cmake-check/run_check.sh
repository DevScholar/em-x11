#!/usr/bin/env bash
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../.." && pwd)
EMSDK=${EMSDK:-/workspace/emsdk}
LLVM_BIN=${LLVM_BIN:-/workspace/llvm23-release/bin}
BUILD=${BUILD:-$HERE/build}
PATH_PREFIX=${PATH_PREFIX:-/workspace/cmake-venv/bin}

source "$EMSDK/emsdk_env.sh" >/dev/null 2>&1
export PATH="$PATH_PREFIX:$PATH"

rm -rf "$BUILD"
mkdir -p "$BUILD"
emcmake cmake -S "$HERE" -B "$BUILD" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DEM_X11_FORK_PASS=ON \
  -DEM_X11_FORK_PLUGIN="$REPO/tools/fork-pass/forkable_coroutinize.so" \
  -DEM_X11_FORK_OPT="$LLVM_BIN/opt" \
  -DEM_X11_FORK_KERNEL="$REPO/tools/fork-pass/kernel.c" \
  > "$BUILD/configure.log" 2>&1 || { tail -20 "$BUILD/configure.log"; exit 1; }

cmake --build "$BUILD" > "$BUILD/build.log" 2>&1 || { tail -30 "$BUILD/build.log"; exit 1; }

cp "$BUILD/fork-check.js" "$BUILD/fork-check.cjs"
output=$(node "$BUILD/fork-check.cjs")
echo "$output"
case "$output" in
  *"parent 22 child 21"*)
    echo "PASS the fork pass runs through cmake, emcc and the stock link" ;;
  *)
    echo "FAIL unexpected fork result"
    exit 1 ;;
esac
