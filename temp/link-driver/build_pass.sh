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
# The plugin has to use the same C++ runtime as the opt binary it is loaded
# into. The release opt links libstdc++ and takes the sysroot headers. A host opt
# built from the cached LLVM tree links libc++ and takes the compiler headers,
# which STDLIB=none selects.
STDLIB=${STDLIB:-libstdc++}

if [ ! -e "$LINKER" ]; then
  ln -s "$EMSDK/upstream/bin/lld" "$LINKER"
fi

COMMON_FLAGS=(-std=c++17 -O2 -fPIC -fno-rtti -fno-exceptions
              -I"$ROOT/include")

if [ "$STDLIB" = "none" ]; then
  "$CXX" "${COMMON_FLAGS[@]}" -shared \
    "$HERE/forkable_link_pass.cpp" \
    -o "$HERE/forkable_link_pass.so"
  exit 0
fi

"$CXX" "${COMMON_FLAGS[@]}" -stdlib="$STDLIB" -shared \
  -isystem "$GCC" \
  -isystem "$GCC_ARCH" \
  -isystem "$GLIBC/usr/include" \
  -isystem "$GLIBC/usr/include/x86_64-linux-gnu" \
  -fuse-ld="$LINKER" -nostdlib \
  "$HERE/forkable_link_pass.cpp" \
  -o "$HERE/forkable_link_pass.so"
