#!/usr/bin/env bash
#
# run_libcexec.sh -- the libc fork and execve entry points.
#
# The parent program includes <unistd.h> and calls fork, execve and waitpid with
# no explicit markers. The pass rewrites fork and execve into kernel requests
# and leaves the markers as the low level interface. The child execs
# `/bin/prog_b`, the host looks the path up in its table and starts the second
# instance, and the parent reaps the exit code through the standard waitpid.
#
# The checks are that no `call i32 @fork()` or `call i32 @execve(` survives, that
# the kernel requests are there instead, and that the two instances return the
# same numbers as the marker demo. The path is 11 bytes, the arguments are 6 and
# 5 bytes, the environment is 9 bytes, so the child exits 231 and the parent
# reports 11 * 100 + 2 * 10 + 231 = 1351.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-libcexec"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-libcexec/parent.c" -o parent.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-libcexec/child.c" -o child.bc
emcc -emit-llvm -c "$KERNEL" -o kernel.bc

build_module() {
  local name="$1"
  "$LLVM_LINK" "$name.bc" kernel.bc -o "$name-merged.bc"
  "$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize \
    "$name-merged.bc" -o "$name-transformed.bc"
  "$LLVM_DIS" "$name-transformed.bc" -o "$name-transformed.ll"
}

build_module parent
build_module child

grep -q "define ptr @prog_a.coro" parent-transformed.ll \
  || { echo "FAIL prog_a was not turned into a coroutine"; exit 1; }
body=$(awk "/^define.*@prog_a[.]coro[(]/,/^}/" parent-transformed.ll)
case "$body" in
  *"@forkable_kernel_request_fork"*) : ;;
  *) echo "FAIL the libc fork call did not become a kernel request"; exit 1 ;;
esac
case "$body" in
  *"@forkable_kernel_request_exec_path(ptr"*) : ;;
  *) echo "FAIL the libc execve call did not become a kernel request"; exit 1 ;;
esac
if grep -q "call i32 @fork()" parent-transformed.ll; then
  echo "FAIL a call to the libc fork survived the pass"
  exit 1
fi
if grep -q "call i32 @execve(" parent-transformed.ll; then
  echo "FAIL a call to the libc execve survived the pass"
  exit 1
fi
echo "PASS libc fork and execve became kernel requests at the call sites"

grep -q "define ptr @prog_b.coro" child-transformed.ll \
  || { echo "FAIL prog_b was not turned into a coroutine"; exit 1; }
echo "PASS the second module is a plain program with its own frame"

printf '{"type":"module"}\n' > package.json
emcc parent-transformed.bc -o parent.mjs --no-entry \
  -sEXPORTED_FUNCTIONS=_em_x11_exec_start,_em_x11_exec_status,_em_x11_exec_finish,_forkable_kernel_exec_path,_forkable_kernel_exec_argc,_forkable_kernel_exec_argv,_forkable_kernel_exec_envc,_forkable_kernel_exec_env \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8,UTF8ToString
emcc child-transformed.bc -o child.mjs --no-entry \
  -sEXPORTED_FUNCTIONS=_em_x11_child_main,_forkable_kernel_argument_block,_forkable_kernel_argument_capacity \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8

cp "$REPO_ROOT/temp/fork-libcexec/run.mjs" run.mjs
output=$("$NODE" run.mjs)
echo "$output"

expected="exec path parent 1351 child 231 program /bin/prog_b args prog_b,alpha env MODE=test"
case "$output" in
  *"$expected"*) : ;;
  *) echo "FAIL expected $expected"; exit 1 ;;
esac
echo "PASS libc fork returned twice and execve started the second instance"
