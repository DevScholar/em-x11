#!/usr/bin/env bash
#
# run_poll.sh -- the second instance takes a remote signal on its own.
#
# The new module is linked with a small JavaScript library, so the kernel can
# ask the host for a queued signal at every turn. The host runs the new program
# with one plain resume, not a step loop: the parent sends the signal, the host
# queues it on the child module, and the kernel picks it up between two of its
# own turns while the suspend loop is still running.
#
# The parent returns 1 * 100000 + 1 * 10000 + 1 * 1000 + 2 * 10 + 46 = 111066,
# the same as the step demo, which shows both paths deliver the signal.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-signal-poll"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-signal-poll/parent.c" -o parent.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-signal-poll/child.c" -o child.bc
emcc -emit-llvm -c "$KERNEL" -o kernel.bc
# The second instance links a JavaScript poll hook, so its kernel build keeps the
# external reference instead of the zero stub.
emcc -emit-llvm -c "$KERNEL" -DFORKABLE_HOST_POLL -o kernel-poll.bc

build_module() {
  local name="$1"
  local kernel="$2"
  "$LLVM_LINK" "$name.bc" "$kernel" -o "$name-merged.bc"
  "$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize \
    "$name-merged.bc" -o "$name-transformed.bc"
  "$LLVM_DIS" "$name-transformed.bc" -o "$name-transformed.ll"
}

build_module parent kernel.bc
build_module child kernel-poll.bc

if ! grep -q "@forkable_host_poll_signal" child-transformed.ll; then
  echo "FAIL the kernel lost its host poll hook"
  exit 1
fi
echo "PASS the second instance keeps the host poll hook"

printf '{"type":"module"}\n' > package.json
emcc parent-transformed.bc -o parent.mjs --no-entry \
  -sEXPORTED_FUNCTIONS=_em_x11_poll_start,_em_x11_poll_status,_em_x11_poll_resume,_em_x11_poll_finish,_forkable_kernel_exec_path,_forkable_kernel_exec_argc,_forkable_kernel_exec_argv,_forkable_kernel_exec_envc,_forkable_kernel_exec_env,_forkable_kernel_exec_fd_count,_forkable_kernel_exec_fd,_forkable_kernel_exec_fd_mode,_forkable_kernel_exec_fd_token,_forkable_kernel_host_buffer,_forkable_kernel_host_write,_forkable_kernel_remote_signal_number \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8,UTF8ToString
emcc child-transformed.bc -o child.mjs --no-entry \
  --js-library "$REPO_ROOT/temp/fork-signal-poll/signal_poll.js" \
  -sEXPORTED_FUNCTIONS=_em_x11_child_main,_em_x11_child_status,_forkable_kernel_argument_block,_forkable_kernel_argument_capacity,_forkable_kernel_attach_relay,_forkable_kernel_attach_relay_read,_forkable_kernel_write_size,_forkable_kernel_write_address,_forkable_kernel_write_token,_forkable_kernel_write_complete,_forkable_kernel_resume \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8

cp "$REPO_ROOT/temp/fork-signal-poll/run.mjs" run.mjs
output=$("$NODE" run.mjs)
echo "$output"

case "$output" in
  *"signal poll parent 111066 child 46"*) : ;;
  *) echo "FAIL expected signal poll parent 111066 child 46"; exit 1 ;;
esac
echo "PASS the second instance polled the queued signal during its own run"
