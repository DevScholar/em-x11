#!/usr/bin/env bash
#
# run_relay_offset.sh -- a relayed write that keeps its offset.
#
# The new program forks two writers and both write 200 bytes into the relayed
# descriptor of the first instance. The parent pipe holds 128, so the first writer
# fills it and parks and the second writer parks on its first request. The host
# drains the pipe and wakes the writers with one call, which has to move both.
#
# The parent returns 40 * 1000 + 24 = 40024, the reader count divided by ten and
# the exit code of the new program, which is 24 when both writers wrote 200.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-relay-two-writers"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-relay-two-writers/parent.c" -o parent.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-relay-two-writers/child.c" -o child.bc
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

if ! grep -q "microkernel_write_complete" child-transformed.ll; then
  echo "FAIL the relay write path is missing from the second instance"
  exit 1
fi
echo "PASS the second instance keeps the relay write path"

printf '{"type":"module"}\n' > package.json
emcc parent-transformed.bc -o parent.mjs --no-entry \
  -sEXPORTED_FUNCTIONS=_em_x11_two_start,_em_x11_two_status,_em_x11_two_resume,_em_x11_two_finish,_microkernel_exec_path,_microkernel_exec_argc,_microkernel_exec_argv,_microkernel_exec_envc,_microkernel_exec_env,_microkernel_exec_fd_count,_microkernel_exec_fd,_microkernel_exec_fd_mode,_microkernel_exec_fd_token,_microkernel_host_buffer,_microkernel_host_write \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8,UTF8ToString
emcc child-transformed.bc -o child.mjs --no-entry \
  -sEXPORTED_FUNCTIONS=_em_x11_child_main,_em_x11_child_status,_microkernel_argument_block,_microkernel_attach_relay,_microkernel_attach_relay_read,_microkernel_write_size,_microkernel_write_address,_microkernel_write_token,_microkernel_write_complete,_microkernel_wake_writer,_microkernel_resume \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8

cp "$REPO_ROOT/temp/fork-relay-two-writers/run.mjs" run.mjs
output=$("$NODE" run.mjs)
echo "$output"

case "$output" in
  *"relay two parent 40024 child 24 wake "*) : ;;
  *) echo "FAIL expected relay two parent 40024 child 24"; exit 1 ;;
esac
wake=$(printf '%s\n' "$output" | sed -n 's/.* wake \([0-9][0-9]*\)$/\1/p')
if [ "${wake:-0}" -lt 2 ]; then
  echo "FAIL expected the queue to serve both parked writers"
  exit 1
fi
echo "PASS the queue served both parked writers and the reader saw 400 bytes"
