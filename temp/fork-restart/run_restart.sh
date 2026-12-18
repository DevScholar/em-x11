#!/usr/bin/env bash
#
# run_restart.sh -- SA_RESTART against a plain handler.
#
# The pass rewrites sigaction, kill, read and waitpid into kernel calls. A child
# sends a signal and writes one byte. With SA_RESTART the interrupted read is
# reissued and returns the byte. Without the flag the same read returns minus
# one with EINTR.
#
# The parent returns 1 * 10000 + 1 * 1000 + 1 * 100 + 1 * 10 + 1 = 11111.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-restart"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-restart/restart.c" -o restart.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-restart/host.c" -o host.bc
emcc -emit-llvm -c "$KERNEL" -o kernel.bc
"$LLVM_LINK" restart.bc host.bc kernel.bc -o merged.bc
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize merged.bc \
  -o transformed.bc
"$LLVM_DIS" transformed.bc -o transformed.ll

body=$(awk "/^define.*@prog_restart[.]coro[(]/,/^}/" transformed.ll)
for request in forkable_kernel_sigaction forkable_kernel_kill \
               forkable_kernel_request_read forkable_kernel_request_wait; do
  case "$body" in
    *"@$request"*) : ;;
    *) echo "FAIL the kernel call $request is missing"; exit 1 ;;
  esac
done
echo "PASS the signal and descriptor calls became kernel calls"

printf '{"type":"module"}\n' > package.json
emcc transformed.bc -o restart.mjs

cat > run.mjs <<'EOF'
import factory from './restart.mjs';
await factory();
EOF

output=$("$NODE" run.mjs)
echo "$output"
case "$output" in
  *"restart parent 11111"*) : ;;
  *) echo "FAIL expected restart parent 11111"; exit 1 ;;
esac
echo "PASS the SA_RESTART read was reissued and the plain one reported EINTR"
