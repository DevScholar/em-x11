#!/usr/bin/env bash
#
# run_signal_instance.sh -- a signal to a process in the second instance.
#
# The child moves the pipe ends to descriptor 0 and 1 and execs. The new
# program writes a readiness byte and parks on a relayed read. The parent sends
# SIGUSR1 to the exec'd pid, which has no live slot in the first instance, so
# the kernel stops with status 5 and reports the target and the number. The host
# delivers the signal into the second instance, where the handler runs and the
# parked read reports minus one with EINTR.
#
# The parent returns 1 * 100000 + 1 * 10000 + 1 * 1000 + 2 * 10 + 43 = 111063.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-signal-instance"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-signal-instance/parent.c" -o parent.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-signal-instance/child.c" -o child.bc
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

body=$(awk "/^define.*@prog_signal[.]coro[(]/,/^}/" parent-transformed.ll)
for request in forkable_kernel_kill forkable_kernel_request_read \
               forkable_kernel_request_exec_path; do
  case "$body" in
    *"@$request"*) : ;;
    *) echo "FAIL the kernel call $request is missing"; exit 1 ;;
  esac
done
echo "PASS the parent sends its signal through a kernel call"

child_body=$(awk "/^define.*@prog_signal_child[.]coro[(]/,/^}/" child-transformed.ll)
for request in forkable_kernel_sigaction forkable_kernel_request_read \
               forkable_kernel_request_write; do
  case "$child_body" in
    *"@$request"*) : ;;
    *) echo "FAIL the child kernel call $request is missing"; exit 1 ;;
  esac
done
echo "PASS the new program installs its handler and parks through kernel calls"

printf '{"type":"module"}\n' > package.json
emcc parent-transformed.bc -o parent.mjs --no-entry \
  -sEXPORTED_FUNCTIONS=_em_x11_signal_start,_em_x11_signal_status,_em_x11_signal_resume,_em_x11_signal_finish,_forkable_kernel_exec_path,_forkable_kernel_exec_argc,_forkable_kernel_exec_argv,_forkable_kernel_exec_envc,_forkable_kernel_exec_env,_forkable_kernel_exec_fd_count,_forkable_kernel_exec_fd,_forkable_kernel_exec_fd_mode,_forkable_kernel_exec_fd_token,_forkable_kernel_host_buffer,_forkable_kernel_host_write,_forkable_kernel_remote_signal_pid,_forkable_kernel_remote_signal_number \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8,UTF8ToString
emcc child-transformed.bc -o child.mjs --no-entry \
  -sEXPORTED_FUNCTIONS=_em_x11_child_main,_em_x11_child_status,_forkable_kernel_argument_block,_forkable_kernel_argument_capacity,_forkable_kernel_attach_relay,_forkable_kernel_attach_relay_read,_forkable_kernel_deliver_signal,_forkable_kernel_write_size,_forkable_kernel_write_address,_forkable_kernel_write_token,_forkable_kernel_write_complete,_forkable_kernel_read_size,_forkable_kernel_read_address,_forkable_kernel_read_token,_forkable_kernel_read_complete,_forkable_kernel_resume \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8

cp "$REPO_ROOT/temp/fork-signal-instance/run.mjs" run.mjs
output=$("$NODE" run.mjs)
echo "$output"

case "$output" in
  *"signal instance parent 111063 child 43"*) : ;;
  *) echo "FAIL expected signal instance parent 111063 child 43"; exit 1 ;;
esac
echo "PASS the signal crossed into the second instance and interrupted its read"
