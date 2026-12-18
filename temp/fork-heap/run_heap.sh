#!/usr/bin/env bash
#
# run_heap.sh -- heap blocks of three sizes crossed by fork.
#
# The kernel copies the libc static span and the arena from __heap_base to the
# break when it forks, up to FORKABLE_ARENA_MAX. The program fills a block
# before the fork and overwrites it in the parent afterwards, and the child
# scans it, so the first changed byte is where the copy stopped. The small and
# wide stages must survive whole. The third stage pushes the break past the
# stride, where the fork must report minus one and ENOMEM instead of starting a
# child with a truncated heap.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-heap"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-heap/heap.c" -o heap.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-heap/host.c" -o host.bc
emcc -emit-llvm -c "$KERNEL" -o kernel.bc
"$LLVM_LINK" heap.bc host.bc kernel.bc -o merged.bc
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize merged.bc -o transformed.bc
"$LLVM_DIS" transformed.bc -o transformed.ll

grep -q "define ptr @heap_probe.coro" transformed.ll \
  || { echo "FAIL the heap probe was not turned into a coroutine"; exit 1; }
body=$(awk "/^define.*@heap_probe[.]coro[(]/,/^}/" transformed.ll)
case "$body" in
  *"@forkable_kernel_request_wait"*) : ;;
  *) echo "FAIL the heap probe lost its wait request"; exit 1 ;;
esac
echo "PASS the heap probe kept a frame and a wait request"

printf '{"type":"module"}\n' > package.json
emcc transformed.bc -o heap.mjs

cat > run.mjs <<'EOF'
import factory from './heap.mjs';
await factory();
EOF

output=$("$NODE" run.mjs)
echo "$output"

case "$output" in
  *"heap result small 255"*) echo "PASS the small block survived the fork" ;;
  *)
    echo "FAIL the child lost the small block"
    echo "the result is the first changed offset divided by 4096, or 255 for none"
    exit 1
    ;;
esac

case "$output" in
  *"heap result wide 255"*) echo "PASS the wide block survived the fork" ;;
  *)
    echo "FAIL the child lost the wide block"
    exit 1
    ;;
esac

case "$output" in
  *"heap third fork -1"*) : ;;
  *)
    echo "FAIL the fork past the arena stride was not refused"
    exit 1
    ;;
esac
case "$output" in
  *"heap third fork -1 errno 48"*) echo "PASS the fork past the arena stride reported ENOMEM" ;;
  *)
    echo "FAIL the refused fork carried the wrong errno"
    exit 1
    ;;
esac

peak=$(awk '/heap arena peak/ {print $4}' <<<"$output")
limit=$(awk '/heap arena peak/ {print $6}' <<<"$output")
refused=$(awk '/heap arena peak/ {print $8}' <<<"$output")
if [ "$refused" != "1" ]; then
  echo "FAIL expected one refused fork, got $refused"
  exit 1
fi
if [ "$peak" -le "$limit" ]; then
  echo "FAIL the break $peak did not pass the stride $limit"
  exit 1
fi
echo "PASS the break passed the stride, peak $peak limit $limit, one refusal"
