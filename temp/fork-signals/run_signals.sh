#!/usr/bin/env bash
#
# run_signals.sh -- kill, raise and an installed handler across fork.
#
# The pass rewrites kill, raise and the modelled signal numbers into kernel
# calls. The kernel delivers a pending signal at the target turn, so the default
# action ends a blocked child with SIGTERM 15 in the low byte of the wait status,
# an ignored signal changes nothing, and an installed handler runs before the
# interrupted read returns minus one. The child also signals the parent, which
# runs its own handler.
#
# The parent returns 1 * 1000000 + 15 * 10000 + 3 * 100 + 43 = 1150343. The
# handler runs before the interrupted read returns minus one with EINTR.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-signals"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-signals/signals.c" -o signals.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-signals/host.c" -o host.bc
emcc -emit-llvm -c "$KERNEL" -o kernel.bc
"$LLVM_LINK" signals.bc host.bc kernel.bc -o merged.bc
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize merged.bc \
  -o transformed.bc
"$LLVM_DIS" transformed.bc -o transformed.ll

body=$(awk "/^define.*@prog_signals[.]coro[(]/,/^}/" transformed.ll)
for request in forkable_kernel_signal forkable_kernel_kill \
               forkable_kernel_raise forkable_kernel_request_read; do
  case "$body" in
    *"@$request"*) : ;;
    *) echo "FAIL the kernel call $request is missing"; exit 1 ;;
  esac
done
if grep -q "call i32 @raise(" transformed.ll; then
  echo "FAIL a call to the libc raise survived the pass"
  exit 1
fi
if grep -q "call i32 @kill(" transformed.ll; then
  echo "FAIL a call to the libc kill survived the pass"
  exit 1
fi
if grep -q "call.*@signal(" transformed.ll; then
  echo "FAIL a call to the libc signal survived the pass"
  exit 1
fi
echo "PASS kill, raise and the signal calls became kernel calls"

printf '{"type":"module"}\n' > package.json
emcc transformed.bc -o signals.mjs

cat > run.mjs <<'EOF'
import factory from './signals.mjs';
await factory();
EOF

output=$("$NODE" run.mjs)
echo "$output"
case "$output" in
  *"signals parent 1150343"*) : ;;
  *) echo "FAIL expected signals parent 1150343"; exit 1 ;;
esac
echo "PASS the default action, the ignored signal and both handlers ran"
