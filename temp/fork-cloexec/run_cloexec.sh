#!/usr/bin/env bash
#
# run_cloexec.sh -- close on exec descriptors across an exec into a second
# instance.
#
# The pass rewrites pipe2, fcntl, dup2, close, read and execve into kernel
# calls. The child holds three pipes, one created with O_CLOEXEC, one marked
# with FD_CLOEXEC through fcntl and one plain. The exec closes the first two
# pairs, so the kernel exports one descriptor and the new program writes its
# message through it.
#
# The parent returns 11 * 100 + 2 * 10 + 7 = 1127, and the exported descriptor
# count is 1. A build without the flag handling would export 5 descriptors and
# the stray write in the new program would add ten to its exit code.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-cloexec"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-cloexec/parent.c" -o parent.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-cloexec/child.c" -o child.bc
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

body=$(awk "/^define.*@prog_a[.]coro[(]/,/^}/" parent-transformed.ll)
for request in forkable_kernel_pipe2 forkable_kernel_fcntl \
               forkable_kernel_dup2 forkable_kernel_close \
               forkable_kernel_request_read forkable_kernel_request_exec_path; do
  case "$body" in
    *"@$request"*) : ;;
    *) echo "FAIL the kernel call $request is missing"; exit 1 ;;
  esac
done
if grep -q "call i32 @pipe2(" parent-transformed.ll; then
  echo "FAIL a call to the libc pipe2 survived the pass"
  exit 1
fi
if grep -q "call i32 @fcntl(" parent-transformed.ll; then
  echo "FAIL a call to the libc fcntl survived the pass"
  exit 1
fi
if grep -q "call i32 @execve(" parent-transformed.ll; then
  echo "FAIL a call to the libc execve survived the pass"
  exit 1
fi
echo "PASS pipe2, fcntl and the descriptor calls became kernel calls"

printf '{"type":"module"}\n' > package.json
emcc parent-transformed.bc -o parent.mjs --no-entry \
  -sEXPORTED_FUNCTIONS=_em_x11_cloexec_start,_em_x11_cloexec_status,_em_x11_cloexec_finish,_forkable_kernel_exec_path,_forkable_kernel_exec_argc,_forkable_kernel_exec_argv,_forkable_kernel_exec_envc,_forkable_kernel_exec_env,_forkable_kernel_exec_fd_count,_forkable_kernel_exec_fd,_forkable_kernel_exec_fd_mode,_forkable_kernel_exec_fd_token,_forkable_kernel_host_buffer,_forkable_kernel_host_write \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8,UTF8ToString
emcc child-transformed.bc -o child.mjs --no-entry \
  -sEXPORTED_FUNCTIONS=_em_x11_child_main,_em_x11_child_status,_forkable_kernel_argument_block,_forkable_kernel_argument_capacity,_forkable_kernel_attach_relay,_forkable_kernel_write_size,_forkable_kernel_write_address,_forkable_kernel_write_token,_forkable_kernel_write_complete,_forkable_kernel_resume \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8

cp "$REPO_ROOT/temp/fork-cloexec/run.mjs" run.mjs
output=$("$NODE" run.mjs)
echo "$output"

case "$output" in
  *"cloexec parent 1127 execfds 1 child 7"*) : ;;
  *) echo "FAIL expected cloexec parent 1127 execfds 1 child 7"; exit 1 ;;
esac
echo "PASS the close on exec descriptors were dropped and the plain one carried the message"
