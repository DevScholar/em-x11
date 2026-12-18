#!/usr/bin/env bash
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
EMSDK=${EMSDK:-/workspace/emsdk}
ROOT=${ROOT:-/workspace/llvm-project}
CXX=${CXX:-$EMSDK/upstream/bin/clang++}
LINKER=${LINKER:-$HERE/ld.lld}
GLIBC=${GLIBC:-/tmp/glibc-dev}

if [ ! -e "$LINKER" ]; then
  ln -s "$EMSDK/upstream/bin/lld" "$LINKER"
fi

"$CXX" -std=c++17 -O2 -fPIC -shared -fno-rtti -fno-exceptions \
  -nostdinc++ \
  -isystem "$ROOT/libcxx/include" \
  -isystem "$ROOT/libcxx-config" \
  -isystem "$GLIBC/usr/include" \
  -isystem "$GLIBC/usr/include/x86_64-linux-gnu" \
  -I"$ROOT/generated" \
  -I"$ROOT/llvm/include" \
  -fuse-ld="$LINKER" -nostdlib \
  "$(dirname "$0")/forkable_probe_pass.cpp" \
  -o "$(dirname "$0")/forkable_probe.so"
