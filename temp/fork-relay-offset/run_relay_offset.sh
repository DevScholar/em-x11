#!/usr/bin/env bash
#
# run_relay_offset.sh -- a relayed write that keeps its offset.
#
# The new program writes 200 bytes into a descriptor that belongs to the first
# instance. The parent pipe holds 128, so the host can take only part of the
# first request. The kernel keeps the count it moved and hands the rest over on
# the next turn, so the reader child sees each byte exactly once.
#
# The parent returns 20 * 1000 + 200 = 20200, the reader count divided by ten and
# the exit code of the new program. A kernel that re-sent the whole buffer would
# give the reader 328 bytes and the result would be 32200.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-relay-offset"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-relay-offset/parent.c" -o parent.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-relay-offset/child.c" -o child.bc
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

if ! grep -q "forkable_kernel_write_complete" child-transformed.ll; then
  echo "FAIL the relay write path is missing from the second instance"
  exit 1
fi
echo "PASS the second instance keeps the relay write path"

printf '{"type":"module"}\n' > package.json
emcc parent-transformed.bc -o parent.mjs --no-entry \
  -sEXPORTED_FUNCTIONS=_em_x11_relay_start,_em_x11_relay_status,_em_x11_relay_resume,_em_x11_relay_finish,_forkable_kernel_exec_path,_forkable_kernel_exec_argc,_forkable_kernel_exec_argv,_forkable_kernel_exec_envc,_forkable_kernel_exec_env,_forkable_kernel_exec_fd_count,_forkable_kernel_exec_fd,_forkable_kernel_exec_fd_mode,_forkable_kernel_exec_fd_token,_forkable_kernel_host_buffer,_forkable_kernel_host_write \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8,UTF8ToString
emcc child-transformed.bc -o child.mjs --no-entry \
  -sEXPORTED_FUNCTIONS=_em_x11_child_main,_em_x11_child_status,_forkable_kernel_argument_block,_forkable_kernel_attach_relay,_forkable_kernel_attach_relay_read,_forkable_kernel_write_size,_forkable_kernel_write_address,_forkable_kernel_write_token,_forkable_kernel_write_complete,_forkable_kernel_wake_writer,_forkable_kernel_resume \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8

cp "$REPO_ROOT/temp/fork-relay-offset/run.mjs" run.mjs
output=$("$NODE" run.mjs)
echo "$output"

case "$output" in
  *"relay offset parent 20200 child 200"*) : ;;
  *) echo "FAIL expected relay offset parent 20200 child 200"; exit 1 ;;
esac
echo "PASS the relayed write kept its offset and the reader saw each byte once"
