#!/usr/bin/env bash
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
EMSDK=${EMSDK:-/workspace/emsdk}
ROOT=${ROOT:-/workspace/llvm23-release}
CXX=${CXX:-$EMSDK/upstream/bin/clang++}
LINKER=${LINKER:-$HERE/ld.lld}
GLIBC=${GLIBC:-/tmp/glibc-dev}
GCC=${GCC:-/tmp/gcc-dev/root/usr/include/c++/14}
GCC_ARCH=${GCC_ARCH:-/tmp/gcc-dev/root/usr/include/x86_64-linux-gnu/c++/14}

if [ ! -e "$LINKER" ]; then
  ln -s "$EMSDK/upstream/bin/lld" "$LINKER"
fi

"$CXX" -std=c++17 -O2 -fPIC -shared -fno-rtti -fno-exceptions \
  -stdlib=libstdc++ \
  -isystem "$GCC" \
  -isystem "$GCC_ARCH" \
  -isystem "$GLIBC/usr/include" \
  -isystem "$GLIBC/usr/include/x86_64-linux-gnu" \
  -I"$ROOT/include" \
  -fuse-ld="$LINKER" -nostdlib \
  "$HERE/forkable_coroutinize_pass.cpp" \
  -o "$HERE/forkable_coroutinize.so"
