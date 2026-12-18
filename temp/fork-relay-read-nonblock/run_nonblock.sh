#!/usr/bin/env bash
#
# run_relay_offset.sh -- a relayed write that keeps its offset.
#
# The new program puts the relayed descriptor into nonblocking mode and reads
# five times. An empty pipe returns minus one with EAGAIN and never parks, a
# partial answer returns the count that landed instead of asking again, and the
# last read has no data at all and sees the end of the stream.
#
# The exit code packs the five outcomes as 16 + 8 + 4 + 2 + 1 = 31, and the parent
# reports that code.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-relay-read-nonblock"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-relay-read-nonblock/parent.c" -o parent.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-relay-read-nonblock/child.c" -o child.bc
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

if ! grep -q "forkable_kernel_read_complete" child-transformed.ll; then
  echo "FAIL the relay read path is missing from the second instance"
  exit 1
fi
echo "PASS the second instance keeps the relay read path"

printf '{"type":"module"}\n' > package.json
emcc parent-transformed.bc -o parent.mjs --no-entry \
  -sEXPORTED_FUNCTIONS=_em_x11_nb_start,_em_x11_nb_status,_em_x11_nb_resume,_em_x11_nb_finish,_forkable_kernel_exec_path,_forkable_kernel_exec_argc,_forkable_kernel_exec_argv,_forkable_kernel_exec_envc,_forkable_kernel_exec_env,_forkable_kernel_exec_fd_count,_forkable_kernel_exec_fd,_forkable_kernel_exec_fd_mode,_forkable_kernel_exec_fd_token,_forkable_kernel_host_buffer,_forkable_kernel_host_write,_forkable_kernel_host_read \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8,UTF8ToString
emcc child-transformed.bc -o child.mjs --no-entry \
  -sEXPORTED_FUNCTIONS=_em_x11_child_main,_em_x11_child_status,_forkable_kernel_argument_block,_forkable_kernel_attach_relay,_forkable_kernel_attach_relay_read,_forkable_kernel_read_size,_forkable_kernel_read_address,_forkable_kernel_read_complete,_forkable_kernel_wake_reader,_forkable_kernel_resume \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8

cp "$REPO_ROOT/temp/fork-relay-read-nonblock/run.mjs" run.mjs
output=$("$NODE" run.mjs)
echo "$output"

case "$output" in
  *"relay nonblock parent 31 child 31"*) : ;;
  *) echo "FAIL expected relay nonblock parent 31 child 31"; exit 1 ;;
esac
echo "PASS the nonblocking relay reads returned without parking"
