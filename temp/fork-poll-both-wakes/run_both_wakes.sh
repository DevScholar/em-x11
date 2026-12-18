#!/usr/bin/env bash
#
# run_relay_offset.sh -- a relayed write that keeps its offset.
#
# One pipe carries a parked reader and a parked writer in the second instance.
# Both ends are relayed, so the host owns every transfer. A single poll answer
# with both wake bits set moves the two processes together.
#
# The reader exits 55 when it read the expected word, and the parent reports that
# code. The run prints how many polls the host saw before the wake.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-poll-both-wakes"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-poll-both-wakes/parent.c" -o parent.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-poll-both-wakes/child.c" -o child.bc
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

if ! grep -q "forkable_host_poll_signal" child-transformed.ll; then
  echo "FAIL the poll hook is missing from the second instance"
  exit 1
fi
echo "PASS the second instance keeps the poll hook"

printf '{"type":"module"}\n' > package.json
emcc parent-transformed.bc -o parent.mjs --no-entry \
  -sEXPORTED_FUNCTIONS=_em_x11_both_start,_em_x11_both_status,_em_x11_both_resume,_em_x11_both_finish,_forkable_kernel_exec_path,_forkable_kernel_exec_argc,_forkable_kernel_exec_argv,_forkable_kernel_exec_envc,_forkable_kernel_exec_env,_forkable_kernel_exec_fd_count,_forkable_kernel_exec_fd,_forkable_kernel_exec_fd_mode,_forkable_kernel_exec_fd_token,_forkable_kernel_host_buffer,_forkable_kernel_host_write,_forkable_kernel_host_read \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8,UTF8ToString
emcc child-transformed.bc -o child.mjs --no-entry \
  --js-library "$REPO_ROOT/temp/fork-poll-both-wakes/wake_poll.js" \
  -sEXPORTED_FUNCTIONS=_em_x11_child_main,_em_x11_child_status,_forkable_kernel_argument_block,_forkable_kernel_attach_relay,_forkable_kernel_attach_relay_read,_forkable_kernel_read_size,_forkable_kernel_read_address,_forkable_kernel_read_complete,_forkable_kernel_wake_reader,_forkable_kernel_write_size,_forkable_kernel_write_address,_forkable_kernel_write_token,_forkable_kernel_write_complete,_forkable_kernel_wake_writer,_forkable_kernel_resume \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8

cp "$REPO_ROOT/temp/fork-poll-both-wakes/run.mjs" run.mjs
output=$("$NODE" run.mjs)
echo "$output"

case "$output" in
  *"both wakes parent 24 child 24"*) : ;;
  *) echo "FAIL expected both wakes parent 24 child 24"; exit 1 ;;
esac
echo "PASS one answer woke the parked reader and the parked writer"
