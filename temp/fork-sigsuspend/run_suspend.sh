#!/usr/bin/env bash
#
# run_suspend.sh -- sigsuspend on a pending masked signal.
#
# The pass rewrites sigaction, sigprocmask, sigsuspend, kill, read and waitpid
# into kernel calls. The parent blocks SIGUSR1, the child sends it, and the
# signal waits in the pending mask. sigsuspend swaps in an empty mask, the
# handler runs, the call returns minus one with EINTR, and the previous mask is
# back.
#
# The parent returns 1 * 10000 + 1 * 1000 + 1 * 100 + 1 * 10 + 13 = 11123.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-sigsuspend"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-sigsuspend/suspend.c" -o suspend.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-sigsuspend/host.c" -o host.bc
emcc -emit-llvm -c "$KERNEL" -o kernel.bc
"$LLVM_LINK" suspend.bc host.bc kernel.bc -o merged.bc
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize merged.bc \
  -o transformed.bc
"$LLVM_DIS" transformed.bc -o transformed.ll

body=$(awk "/^define.*@prog_suspend[.]coro[(]/,/^}/" transformed.ll)
for request in forkable_kernel_sigaction forkable_kernel_sigprocmask \
               forkable_kernel_request_sigsuspend forkable_kernel_kill; do
  case "$body" in
    *"@$request"*) : ;;
    *) echo "FAIL the kernel call $request is missing"; exit 1 ;;
  esac
done
if grep -q "call i32 @sigsuspend(" transformed.ll; then
  echo "FAIL a call to the libc sigsuspend survived the pass"
  exit 1
fi
echo "PASS sigsuspend became a park request and a result"

printf '{"type":"module"}\n' > package.json
emcc transformed.bc -o suspend.mjs

cat > run.mjs <<'EOF'
import factory from './suspend.mjs';
await factory();
EOF

output=$("$NODE" run.mjs)
echo "$output"
case "$output" in
  *"suspend parent 11123"*) : ;;
  *) echo "FAIL expected suspend parent 11123"; exit 1 ;;
esac
echo "PASS the pending signal ended sigsuspend and the mask from before came back"
