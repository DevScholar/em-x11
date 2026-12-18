#!/usr/bin/env bash
#
# run_offset.sh -- SA_RESTART after a partial blocking write.
#
# The pass rewrites signal, sigaction, kill, pipe, read, write and waitpid into
# kernel calls. The payload is 200 bytes and the pipe holds 128, so the blocking
# write moves 128 bytes and parks. The reader child takes 64 bytes and sends a
# signal. With SA_RESTART the write continues from byte 128 and returns 200.
# Without the flag it returns 128 with EINTR and a second write moves the last
# 72 bytes. Both readers see exactly 200 bytes, so a restart that rewrote from
# zero would stand out.
#
# The parent returns 1 * 1000000 + 1 * 100000 + 1 * 10000 + 20 * 100 + 20 =
# 1112020.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-restart-offset"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-restart-offset/offset.c" -o offset.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-restart-offset/host.c" -o host.bc
emcc -emit-llvm -c "$KERNEL" -o kernel.bc
"$LLVM_LINK" offset.bc host.bc kernel.bc -o merged.bc
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize merged.bc \
  -o transformed.bc
"$LLVM_DIS" transformed.bc -o transformed.ll

for request in forkable_kernel_sigaction forkable_kernel_request_write \
               forkable_kernel_request_read forkable_kernel_kill; do
  if ! grep -q "@$request(" transformed.ll; then
    echo "FAIL the kernel call $request is missing"
    exit 1
  fi
done
echo "PASS the write and the signal calls became kernel calls"

printf '{"type":"module"}\n' > package.json
emcc transformed.bc -o offset.mjs

cat > run.mjs <<'EOF'
import factory from './offset.mjs';
await factory();
EOF

output=$("$NODE" run.mjs)
echo "$output"
case "$output" in
  *"offset parent 1112020"*) : ;;
  *) echo "FAIL expected offset parent 1112020"; exit 1 ;;
esac
echo "PASS the restarted write kept its offset and the plain one reported a partial count"
