#!/usr/bin/env bash
#
# run_poll.sh -- poll, select, O_NONBLOCK and two children chained by a pipe.
#
# The program uses the standard calls from <poll.h>, <sys/select.h> and
# <fcntl.h>. The pass rewrites poll, select and fcntl into kernel calls. The
# producer writes five bytes, the filter upper cases them and writes them into
# the result pipe, and the parent polls for data, then selects for the end of
# the stream. The first part of the program reads an empty pipe that still has a
# writer, which returns minus one because the descriptor is nonblocking.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-poll"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-poll/poll.c" -o poll.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-poll/host.c" -o host.bc
emcc -emit-llvm -c "$KERNEL" -o kernel.bc
"$LLVM_LINK" poll.bc host.bc kernel.bc -o merged.bc
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize merged.bc \
  -o transformed.bc
"$LLVM_DIS" transformed.bc -o transformed.ll

grep -q "define ptr @prog_poll.coro" transformed.ll \
  || { echo "FAIL prog_poll was not turned into a coroutine"; exit 1; }
body=$(awk "/^define.*@prog_poll[.]coro[(]/,/^}/" transformed.ll)
for request in forkable_kernel_pipe forkable_kernel_fcntl \
               forkable_kernel_request_poll forkable_kernel_request_select \
               forkable_kernel_request_read; do
  case "$body" in
    *"@$request"*) : ;;
    *) echo "FAIL the kernel call $request is missing"; exit 1 ;;
  esac
done
if grep -q "call.*@poll(" transformed.ll; then
  echo "FAIL a call to the libc poll survived the pass"
  exit 1
fi
if grep -q "call.*@select(" transformed.ll; then
  echo "FAIL a call to the libc select survived the pass"
  exit 1
fi
if grep -q "call.*@fcntl(" transformed.ll; then
  echo "FAIL a call to the libc fcntl survived the pass"
  exit 1
fi
echo "PASS poll, select and fcntl became kernel calls"

printf '{"type":"module"}\n' > package.json
emcc transformed.bc -o poll.mjs

cat > run.mjs <<'EOF'
import factory from './poll.mjs';
await factory();
EOF

output=$("$NODE" run.mjs)
echo "$output"
case "$output" in
  *"poll parent 12511"*) : ;;
  *) echo "FAIL expected poll parent 12511"; exit 1 ;;
esac
echo "PASS the parent saw data and the end of the stream through poll and select"
