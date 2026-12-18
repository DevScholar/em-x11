#!/usr/bin/env bash
#
# Build the host opt that loads the fork pass plugin. The plugin has to be
# loaded into an opt of the same LLVM tree the clang in emsdk was built from,
# which is llvm-project e5927fe. The build only needs opt, llvm-link and
# llvm-dis, and the headers are merged into ROOT/include the way an install
# tree has them, because build_pass.sh points -I at ROOT/include.
#
# Usage
#   bash temp/fork-sigwait/build_llvm_host.sh
#
# The tarball comes from the shared environment cache, and the compiler is the
# ziglang package, since this sandbox has no g++ and no libstdc++ headers.

set -euo pipefail

if [ -f /workspace/env/env.sh ]; then
  . /workspace/env/env.sh
fi

CACHE=/trae/shared/agv2_15640597c6921284e15516cc4fbea6707f816371/env
TARBALL="$CACHE/tarballs/llvm-project-e5927fe.tar.gz"
SRC=/workspace/llvm-src
BUILD=/workspace/llvm-build
ROOT=${ROOT:-/workspace/llvm23-release}
ZIG=/workspace/env/venv/lib/python3.13/site-packages/ziglang/zig
JOBS=${JOBS:-5}

mkdir -p /workspace/tc
printf '#!/bin/sh\nexec %s cc "$@"\n' "$ZIG" > /workspace/tc/cc
printf '#!/bin/sh\nexec %s c++ "$@"\n' "$ZIG" > /workspace/tc/cxx
chmod +x /workspace/tc/cc /workspace/tc/cxx

if [ ! -d "$SRC/llvm" ]; then
  mkdir -p "$SRC"
  tar -xzf "$TARBALL" -C "$SRC" --strip-components=1
fi

if [ ! -f "$BUILD/build.ninja" ]; then
  cmake -S "$SRC/llvm" -B "$BUILD" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER=/workspace/tc/cc \
    -DCMAKE_CXX_COMPILER=/workspace/tc/cxx \
    -DCMAKE_AR=/workspace/env/emsdk/upstream/bin/llvm-ar \
    -DCMAKE_RANLIB=/workspace/env/emsdk/upstream/bin/llvm-ranlib \
    -DLLVM_TARGETS_TO_BUILD=WebAssembly \
    -DLLVM_ENABLE_PROJECTS= \
    -DLLVM_INCLUDE_TESTS=OFF \
    -DLLVM_INCLUDE_BENCHMARKS=OFF \
    -DLLVM_INCLUDE_EXAMPLES=OFF \
    -DLLVM_INCLUDE_DOCS=OFF \
    -DLLVM_BUILD_DOCS=OFF \
    -DLLVM_ENABLE_BINDINGS=OFF \
    -DLLVM_ENABLE_TERMINFO=OFF \
    -DLLVM_ENABLE_ZLIB=OFF \
    -DLLVM_ENABLE_ZSTD=OFF \
    -DLLVM_ENABLE_LIBXML2=OFF \
    -DLLVM_ENABLE_LIBEDIT=OFF \
    -DLLVM_ENABLE_RTTI=OFF \
    -DLLVM_ENABLE_EH=OFF
fi

ninja -C "$BUILD" -j "$JOBS" opt llvm-link llvm-dis

mkdir -p "$ROOT/bin" "$ROOT/include"
cp -f "$BUILD/bin/opt" "$BUILD/bin/llvm-link" "$BUILD/bin/llvm-dis" "$ROOT/bin/"
cp -rf "$SRC/llvm/include/." "$ROOT/include/"
cp -rf "$BUILD/include/." "$ROOT/include/"

"$ROOT/bin/opt" --version
