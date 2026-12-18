#!/usr/bin/env bash
#
# run_sigpipe.sh -- pipe2 with open flags and the SIGPIPE default action.
#
# The pass rewrites pipe2 and the SIGPIPE form of signal into kernel calls. The
# nonblocking pair is read empty, which returns minus one. A child that writes
# into a pipe with no reader is ended with 141 by the default action, and a
# child that ignores SIGPIPE gets minus one from the same write. The parent
# returns 1 * 100000 + 2 * 10000 + 141 * 100 + 7 = 134107.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-sigpipe"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-sigpipe/sigpipe.c" -o sigpipe.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-sigpipe/host.c" -o host.bc
emcc -emit-llvm -c "$KERNEL" -o kernel.bc
"$LLVM_LINK" sigpipe.bc host.bc kernel.bc -o merged.bc
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize merged.bc \
  -o transformed.bc
"$LLVM_DIS" transformed.bc -o transformed.ll

body=$(awk "/^define.*@prog_sigpipe[.]coro[(]/,/^}/" transformed.ll)
for request in forkable_kernel_pipe2 forkable_kernel_signal \
               forkable_kernel_request_write; do
  case "$body" in
    *"@$request"*) : ;;
    *) echo "FAIL the kernel call $request is missing"; exit 1 ;;
  esac
done
if grep -q "call.*@pipe2(" transformed.ll; then
  echo "FAIL a call to the libc pipe2 survived the pass"
  exit 1
fi
if grep -q "call.*@signal(" transformed.ll; then
  echo "FAIL a call to the libc signal survived the pass"
  exit 1
fi
echo "PASS pipe2 and the SIGPIPE form of signal became kernel calls"

printf '{"type":"module"}\n' > package.json
emcc transformed.bc -o sigpipe.mjs

cat > run.mjs <<'EOF'
import factory from './sigpipe.mjs';
await factory();
EOF

output=$("$NODE" run.mjs)
echo "$output"
case "$output" in
  *"sigpipe parent 134107"*) : ;;
  *) echo "FAIL expected sigpipe parent 134107"; exit 1 ;;
esac
echo "PASS the default action ended one writer and the ignored signal spared the other"
