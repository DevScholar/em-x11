#!/usr/bin/env bash
#
# run_waitlibc.sh -- wait and waitpid from libc, lowered by the pass.
#
# The test includes <sys/wait.h> and calls the standard entry points. The checks
# are that every call became a kernel wait request, that no libc wait call
# survives in the module, and that the three forms report the right pid and
# status.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-waitlibc"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-wait/waitlibc.c" -o waitlibc.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-wait/host_libc.c" -o host.bc
emcc -emit-llvm -c "$KERNEL" -o kernel.bc
"$LLVM_LINK" waitlibc.bc host.bc kernel.bc -o merged.bc
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize merged.bc -o transformed.bc
"$LLVM_DIS" transformed.bc -o transformed.ll

for name in libc_wait libc_waitpid libc_nohang; do
  grep -q "define ptr @$name.coro" transformed.ll \
    || { echo "FAIL $name was not turned into a coroutine"; exit 1; }
  body=$(awk "/^define.*@$name[.]coro[(]/,/^}/" transformed.ll)
  case "$body" in
    *"@forkable_kernel_request_wait"*) : ;;
    *) echo "FAIL $name lost its wait request"; exit 1 ;;
  esac
done
if grep -q "call i32 @waitpid(\|call i32 @wait(" transformed.ll; then
  echo "FAIL a libc wait call survived the pass"
  exit 1
fi
echo "PASS the libc wait calls became kernel wait requests"

printf '{"type":"module"}\n' > package.json
emcc transformed.bc -o waitlibc.mjs

cat > run.mjs <<'RUNNER'
import factory from './waitlibc.mjs';
await factory();
RUNNER

output=$("$NODE" run.mjs)
echo "$output"

for expected in "libc wait parent 102" "libc waitpid parent 105" "libc nohang parent 126"; do
  case "$output" in
    *"$expected"*) : ;;
    *) echo "FAIL missing output line: $expected"; exit 1 ;;
  esac
done
echo "PASS wait and waitpid reached the kernel and reaped the status"
