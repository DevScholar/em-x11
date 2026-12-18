#!/usr/bin/env bash
#
# run_live.sh -- a signal that reaches the second instance while it runs.
#
# The new program writes a readiness byte and then spends five turns in a
# suspend loop. The host steps the second instance one turn at a time, so it can
# resume the parent between two turns. The parent sends SIGUSR1 to the exec'd
# pid, the parent kernel reports the target with status 5, and the host delivers
# the signal into the running instance. The handler runs before the loop ends,
# which the child exit code records as 46.
#
# The parent returns 1 * 100000 + 1 * 10000 + 1 * 1000 + 2 * 10 + 46 = 111066.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-signal-live"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-signal-live/parent.c" -o parent.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-signal-live/child.c" -o child.bc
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

child_body=$(awk "/^define.*@prog_live_child[.]coro[(]/,/^}/" child-transformed.ll)
case "$child_body" in
  *"@microkernel_sigaction"*) : ;;
  *) echo "FAIL the new program did not install its handler"; exit 1 ;;
esac
echo "PASS the new program installs its handler"

printf '{"type":"module"}\n' > package.json
emcc parent-transformed.bc -o parent.mjs --no-entry \
  -sEXPORTED_FUNCTIONS=_em_x11_live_start,_em_x11_live_status,_em_x11_live_resume,_em_x11_live_finish,_microkernel_exec_path,_microkernel_exec_argc,_microkernel_exec_argv,_microkernel_exec_envc,_microkernel_exec_env,_microkernel_exec_fd_count,_microkernel_exec_fd,_microkernel_exec_fd_mode,_microkernel_exec_fd_token,_microkernel_host_buffer,_microkernel_host_write,_microkernel_remote_signal_number \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8,UTF8ToString
emcc child-transformed.bc -o child.mjs --no-entry \
  -sEXPORTED_FUNCTIONS=_em_x11_child_main,_em_x11_child_status,_microkernel_argument_block,_microkernel_argument_capacity,_microkernel_attach_relay,_microkernel_attach_relay_read,_microkernel_deliver_signal,_microkernel_step,_microkernel_write_size,_microkernel_write_address,_microkernel_write_token,_microkernel_write_complete \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8

cp "$REPO_ROOT/temp/fork-signal-live/run.mjs" run.mjs
output=$("$NODE" run.mjs)
echo "$output"

case "$output" in
  *"signal live parent 111066 child 46"*) : ;;
  *) echo "FAIL expected signal live parent 111066 child 46"; exit 1 ;;
esac
echo "PASS the signal landed while the second instance was in its loop"
