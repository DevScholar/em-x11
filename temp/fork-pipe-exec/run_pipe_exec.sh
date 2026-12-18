#!/usr/bin/env bash
#
# run_pipe_exec.sh -- fork, pipe, dup2 and execve into a second instance.
#
# The child moves the pipe write end to descriptor 1 and execs. The host marks
# the inherited descriptor as a relay in the second instance, so the new
# program's write to descriptor 1 is forwarded into the pipe in the first
# instance. The parent reads the 11 byte message, gets zero at the end of the
# stream because the child closed its ends, and reaps exit code 7. The parent
# returns 11 * 100 + 2 * 10 + 7 = 1127.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-pipe-exec"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-pipe-exec/parent.c" -o parent.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-pipe-exec/child.c" -o child.bc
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
for request in forkable_kernel_pipe forkable_kernel_dup2 \
               forkable_kernel_close forkable_kernel_request_read \
               forkable_kernel_request_exec_path; do
  case "$body" in
    *"@$request"*) : ;;
    *) echo "FAIL the kernel call $request is missing"; exit 1 ;;
  esac
done
if grep -q "call i32 @pipe(" parent-transformed.ll; then
  echo "FAIL a call to the libc pipe survived the pass"
  exit 1
fi
if grep -q "call i32 @execve(" parent-transformed.ll; then
  echo "FAIL a call to the libc execve survived the pass"
  exit 1
fi
echo "PASS the pipe descriptors were set up before the exec"

child_body=$(awk "/^define.*@prog_b[.]coro[(]/,/^}/" child-transformed.ll)
case "$child_body" in
  *"@forkable_kernel_request_write"*) : ;;
  *) echo "FAIL the write in the new program did not become a kernel request"; exit 1 ;;
esac
echo "PASS the new program writes through a kernel request"

printf '{"type":"module"}\n' > package.json
emcc parent-transformed.bc -o parent.mjs --no-entry \
  -sEXPORTED_FUNCTIONS=_em_x11_exec_start,_em_x11_exec_status,_em_x11_exec_finish,_forkable_kernel_exec_path,_forkable_kernel_exec_argc,_forkable_kernel_exec_argv,_forkable_kernel_exec_envc,_forkable_kernel_exec_env,_forkable_kernel_exec_fd_count,_forkable_kernel_exec_fd,_forkable_kernel_exec_fd_mode,_forkable_kernel_exec_fd_token,_forkable_kernel_host_buffer,_forkable_kernel_host_write \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8,UTF8ToString
emcc child-transformed.bc -o child.mjs --no-entry \
  -sEXPORTED_FUNCTIONS=_em_x11_child_main,_em_x11_child_status,_forkable_kernel_argument_block,_forkable_kernel_argument_capacity,_forkable_kernel_attach_relay,_forkable_kernel_write_size,_forkable_kernel_write_address,_forkable_kernel_write_token,_forkable_kernel_write_complete,_forkable_kernel_resume \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8

cp "$REPO_ROOT/temp/fork-pipe-exec/run.mjs" run.mjs
output=$("$NODE" run.mjs)
echo "$output"

case "$output" in
  *"pipe exec parent 1127 child 7"*) : ;;
  *) echo "FAIL expected pipe exec parent 1127 child 7"; exit 1 ;;
esac
echo "PASS the parent read the new program output through the inherited pipe"
