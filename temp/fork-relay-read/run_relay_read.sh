#!/usr/bin/env bash
#
# run_relay_read.sh -- a read on an inherited pipe in the second instance.
#
# The parent writes five bytes into a pipe, forks, and the child moves the read
# end to descriptor 0 and execs. The host marks descriptor 0 as a read relay in
# the second instance, so the read stops the second instance and the host moves
# the bytes out of the pipe in the first instance. The new program reads five
# bytes, then zero at the end of the stream, and returns 51. The parent reaps
# the child and returns 2 * 100 + 51 = 251.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-relay-read"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-relay-read/parent.c" -o parent.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-relay-read/child.c" -o child.bc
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

body=$(awk "/^define.*@prog_reader[.]coro[(]/,/^}/" parent-transformed.ll)
for request in forkable_kernel_pipe forkable_kernel_dup2 \
               forkable_kernel_request_exec_path; do
  case "$body" in
    *"@$request"*) : ;;
    *) echo "FAIL the kernel call $request is missing"; exit 1 ;;
  esac
done
if grep -q "call i32 @execve(" parent-transformed.ll; then
  echo "FAIL a call to the libc execve survived the pass"
  exit 1
fi
echo "PASS the read end was set up and inherited before the exec"

child_body=$(awk "/^define.*@prog_reader_child[.]coro[(]/,/^}/" child-transformed.ll)
case "$child_body" in
  *"@forkable_kernel_request_read"*) : ;;
  *) echo "FAIL the read in the new program did not become a kernel request"; exit 1 ;;
esac
if grep -q "call i32 @read(" child-transformed.ll; then
  echo "FAIL a call to the libc read survived the pass"
  exit 1
fi
echo "PASS the new program reads through a kernel request"

printf '{"type":"module"}\n' > package.json
emcc parent-transformed.bc -o parent.mjs --no-entry \
  -sEXPORTED_FUNCTIONS=_em_x11_relay_start,_em_x11_relay_status,_em_x11_relay_finish,_forkable_kernel_exec_path,_forkable_kernel_exec_argc,_forkable_kernel_exec_argv,_forkable_kernel_exec_envc,_forkable_kernel_exec_env,_forkable_kernel_exec_fd_count,_forkable_kernel_exec_fd,_forkable_kernel_exec_fd_mode,_forkable_kernel_exec_fd_token,_forkable_kernel_host_buffer,_forkable_kernel_host_read,_forkable_kernel_host_write \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8,UTF8ToString
emcc child-transformed.bc -o child.mjs --no-entry \
  -sEXPORTED_FUNCTIONS=_em_x11_child_main,_em_x11_child_status,_forkable_kernel_argument_block,_forkable_kernel_argument_capacity,_forkable_kernel_attach_relay,_forkable_kernel_attach_relay_read,_forkable_kernel_read_size,_forkable_kernel_read_address,_forkable_kernel_read_token,_forkable_kernel_read_complete,_forkable_kernel_write_size,_forkable_kernel_write_address,_forkable_kernel_write_token,_forkable_kernel_write_complete,_forkable_kernel_resume \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8

cp "$REPO_ROOT/temp/fork-relay-read/run.mjs" run.mjs
output=$("$NODE" run.mjs)
echo "$output"

case "$output" in
  *"relay parent 251 child 51"*) : ;;
  *) echo "FAIL expected relay parent 251 child 51"; exit 1 ;;
esac
echo "PASS the second instance read the pipe through a relay"
