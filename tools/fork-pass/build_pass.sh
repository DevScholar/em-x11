#!/usr/bin/env bash
#
# Manual build of the fork pass plugin. The default build builds the same
# plugin through cmake/em_x11_fork_pass.cmake into <build>/fork-pass and loads
# it once to prove it works, so this script is for a host where the project is
# not configured. It writes the plugin next to this script.
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
EMSDK=${EMSDK:-/workspace/emsdk}
ROOT=${ROOT:-/workspace/llvm23-release}
CXX=${CXX:-$EMSDK/upstream/bin/clang++}
LINKER=${LINKER:-$HERE/ld.lld}
GLIBC=${GLIBC:-/workspace/sysroot}
GCC=${GCC:-/workspace/sysroot/usr/include/c++/14}
GCC_ARCH=${GCC_ARCH:-/workspace/sysroot/usr/include/x86_64-linux-gnu/c++/14}
# The plugin has to use the C++ runtime of the opt binary it is loaded into.
# libstdc++ is the default because the release package links it and the Debian
# headers live under the sysroot. A host opt built from the cached LLVM tree
# links libc++ and the plugin takes the headers and the runtime of the compiler
# instead, which STDLIB=none selects. That path links through the compiler
# driver without -nostdlib, so the string functions the plugin calls are part
# of the plugin and the LLVM symbols still resolve from opt.
STDLIB=${STDLIB:-libstdc++}

if [ ! -e "$LINKER" ]; then
  ln -s "$EMSDK/upstream/bin/lld" "$LINKER"
fi

COMMON_FLAGS=(-std=c++17 -O2 -fPIC -fno-rtti -fno-exceptions
              -I"$ROOT/include")

if [ "$STDLIB" = "none" ]; then
  "$CXX" "${COMMON_FLAGS[@]}" -shared \
    "$HERE/forkable_coroutinize_pass.cpp" \
    -o "$HERE/forkable_coroutinize.so"
  exit 0
fi

RUNTIME_FLAGS=(-stdlib="$STDLIB")
if [ "$STDLIB" = "libstdc++" ]; then
  RUNTIME_FLAGS+=(-isystem "$GCC" -isystem "$GCC_ARCH"
                  -isystem "$GLIBC/usr/include"
                  -isystem "$GLIBC/usr/include/x86_64-linux-gnu")
fi

"$CXX" "${COMMON_FLAGS[@]}" "${RUNTIME_FLAGS[@]}" -shared \
  -fuse-ld="$LINKER" -nostdlib \
  "$HERE/forkable_coroutinize_pass.cpp" \
  -o "$HERE/forkable_coroutinize.so"
