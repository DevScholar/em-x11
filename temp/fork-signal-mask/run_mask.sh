#!/usr/bin/env bash
#
# run_mask.sh -- sigaction, sigprocmask and a pending signal.
#
# The pass rewrites sigaction, sigprocmask, kill, read and waitpid into kernel
# calls. The parent blocks SIGUSR1, the child sends it and writes one byte. The
# parent reads the byte without a handler call, then unblocks the signal. The
# kernel delivers it at the next turn, the handler runs, and the read returns
# minus one with EINTR.
#
# The parent returns 1 * 100000 + 1 * 10000 + 1 * 1000 + 1 * 100 + 1 * 10 + 5 =
# 111115.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-signal-mask"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-signal-mask/mask.c" -o mask.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-signal-mask/host.c" -o host.bc
emcc -emit-llvm -c "$KERNEL" -o kernel.bc
"$LLVM_LINK" mask.bc host.bc kernel.bc -o merged.bc
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize merged.bc \
  -o transformed.bc
"$LLVM_DIS" transformed.bc -o transformed.ll

body=$(awk "/^define.*@prog_mask[.]coro[(]/,/^}/" transformed.ll)
for request in forkable_kernel_sigaction forkable_kernel_sigprocmask \
               forkable_kernel_kill forkable_kernel_request_read \
               forkable_kernel_request_wait; do
  case "$body" in
    *"@$request"*) : ;;
    *) echo "FAIL the kernel call $request is missing"; exit 1 ;;
  esac
done
if grep -q "call i32 @sigaction(" transformed.ll; then
  echo "FAIL a call to the libc sigaction survived the pass"
  exit 1
fi
if grep -q "call i32 @sigprocmask(" transformed.ll; then
  echo "FAIL a call to the libc sigprocmask survived the pass"
  exit 1
fi
echo "PASS sigaction and sigprocmask became kernel calls"

printf '{"type":"module"}\n' > package.json
emcc transformed.bc -o mask.mjs

cat > run.mjs <<'EOF'
import factory from './mask.mjs';
await factory();
EOF

output=$("$NODE" run.mjs)
echo "$output"
case "$output" in
  *"mask parent 111115"*) : ;;
  *) echo "FAIL expected mask parent 111115"; exit 1 ;;
esac
echo "PASS the masked signal waited for the unblock and then interrupted the read"
