#!/usr/bin/env bash
#
# run_pipe.sh -- pipe, dup2 and close across fork, with blocking and EOF.
#
# The program uses the standard calls from <unistd.h>. The pass rewrites pipe,
# dup2, close, read and write into kernel calls. The child writes 200 bytes
# through a 128 byte pipe, so it blocks until the parent drains. The parent
# reads four 64 byte chunks and then gets zero at the end of the stream.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-pipe"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-pipe/pipe.c" -o pipe.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-pipe/host.c" -o host.bc
emcc -emit-llvm -c "$KERNEL" -o kernel.bc
"$LLVM_LINK" pipe.bc host.bc kernel.bc -o merged.bc
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize merged.bc \
  -o transformed.bc
"$LLVM_DIS" transformed.bc -o transformed.ll

grep -q "define ptr @prog_a.coro" transformed.ll \
  || { echo "FAIL prog_a was not turned into a coroutine"; exit 1; }
body=$(awk "/^define.*@prog_a[.]coro[(]/,/^}/" transformed.ll)
for request in forkable_kernel_pipe forkable_kernel_close \
               forkable_kernel_request_read forkable_kernel_request_write; do
  case "$body" in
    *"@$request"*) : ;;
    *) echo "FAIL the kernel call $request is missing"; exit 1 ;;
  esac
done
if grep -q "call i32 @pipe(" transformed.ll; then
  echo "FAIL a call to the libc pipe survived the pass"
  exit 1
fi
if grep -q "call i32 @read(" transformed.ll; then
  echo "FAIL a call to the libc read survived the pass"
  exit 1
fi
if grep -q "call i32 @write(" transformed.ll; then
  echo "FAIL a call to the libc write survived the pass"
  exit 1
fi
echo "PASS pipe, close, read and write became kernel calls"

printf '{"type":"module"}\n' > package.json
emcc transformed.bc -o pipe.mjs

cat > run.mjs <<'EOF'
import factory from './pipe.mjs';
await factory();
EOF

output=$("$NODE" run.mjs)
echo "$output"
case "$output" in
  *"pipe parent 20240"*) : ;;
  *) echo "FAIL expected pipe parent 20240"; exit 1 ;;
esac
echo "PASS the child blocked on a full pipe and the parent saw 200 bytes then EOF"
