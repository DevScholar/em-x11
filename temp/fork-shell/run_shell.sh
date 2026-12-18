#!/usr/bin/env bash
#
# run_shell.sh -- a small shell built from fork, execve, pipe, dup2, waitpid,
# poll, open, lseek, unlink and close.
#
# Neither the shell nor the script runner carries a suspend marker. The pass
# finds every suspend point from the libc calls alone, so the sources read like
# ordinary C. The shell hands the instance to the script runner, which runs eight
# lines.
#
#   /bin/shout | upper | /bin/suffix   two programs and one builtin
#   hello | /bin/upper | suffix        one program and two builtins
#   flood | /bin/drain                 a builtin and a program that overlap
#   /bin/big | sink                    a program write that fills the pipe and
#                                      parks until the builtin drains it
#   /bin/spawn                         a program that execs another program
#   /bin/filenest                      a program that execs a program that uses
#                                      the file descriptor opened before it, and
#                                      a program at the same depth that cannot
#                                      see the middle program's private name
#   /bin/hold x8                       eight stages at once
#   hello > captured ; upper < captured > uppercased
#                                      two builtins on named files
#
# A stage whose name is in the path table runs a program in another instance.
# The other stages are builtins in the forked child. The first two lines hold
# three program stages and three builtin stages between them. The kernel keeps
# eight exec slots, but the process table holds eight entries counting the
# script, so seven stages are out at the same time and the eighth fork reports
# minus one, which the peak line below proves. The third line needs the builtin
# and the program to run at the same time because 200 bytes do not fit the pipe.
# The fourth line is the same size of write but the reader is local, so the
# write parks on the relay wait queue and the host wakes it after this instance
# drains.
#
# The nested line starts a program from inside a program, so the inner program
# takes a slot in the second instance and runs in a third one. The nested file
# line does the same with a descriptor, which the leaf reaches through a host
# handle, so the bytes it writes land in the slot the script opened. The same
# leaf opens the names its ancestors created and creates a name of its own. A
# second program at the middle depth checks that the middle program's private name
# is not visible to it, while the leaf, one level down, can open it.
#
# The fourth instance runs one layer below the leaf. The middle program renames a
# file before the fork, so the old name is gone, the new name carries other
# bytes, and the descriptor it kept open still reaches the old bytes. The deep
# program reports that result in two writes on the descriptor chain the leaf
# inherited. A child of the deep program also writes into a spare pipe the script
# filled, so that write meets a full pipe, parks on the relay wait queue and
# wakes when the script drains it after the report.
#
# The file probe seeks both ways in a named file, unlinks its name while the
# descriptor is open, and checks that the bytes and the slot survive until the
# close.
#
# The shell returns 1111111111, one digit for the nested name work, the relay
# write queue, the nested file line with the fourth instance below it, the
# process table limit, the nested exec, the overlapping line, the poll, the first
# line, the second line and the rest. The fourth instance reports its own mask
# as an exit code, so its line reads 15 when every check there passed.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-shell"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-shell/shell.c" -o shell.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-shell/child.c" -o child.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-shell/shout.c" -o shout.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-shell/upper.c" -o upper.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-shell/suffix.c" -o suffix.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-shell/drain.c" -o drain.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-shell/hold.c" -o hold.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-shell/spawn.c" -o spawn.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-shell/inner.c" -o inner.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-shell/filenest.c" -o filenest.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-shell/fileleaf.c" -o fileleaf.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-shell/deep.c" -o deep.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-shell/big.c" -o big.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-shell/sink.c" -o sink.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-shell/probe.c" -o probe.bc
emcc -emit-llvm -c "$KERNEL" -o kernel.bc

build_module() {
  local name="$1"
  "$LLVM_LINK" "$name.bc" kernel.bc -o "$name-merged.bc"
  "$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize \
    "$name-merged.bc" -o "$name-transformed.bc"
  "$LLVM_DIS" "$name-transformed.bc" -o "$name-transformed.ll"
}

build_module shell
build_module child
build_module shout
build_module upper
build_module suffix
build_module drain
build_module hold
build_module spawn
build_module inner
build_module filenest
build_module fileleaf
build_module deep
build_module big
build_module sink
build_module probe

# None of the sources names the marker, so the pass has to have found the
# suspend points from the libc calls.
if grep -q "forkable_suspend" "$REPO_ROOT/temp/fork-shell/shell.c" \
   "$REPO_ROOT/temp/fork-shell/child.c" \
   "$REPO_ROOT/temp/fork-shell/shout.c" \
   "$REPO_ROOT/temp/fork-shell/upper.c" \
   "$REPO_ROOT/temp/fork-shell/suffix.c" \
   "$REPO_ROOT/temp/fork-shell/drain.c" \
   "$REPO_ROOT/temp/fork-shell/hold.c" \
   "$REPO_ROOT/temp/fork-shell/spawn.c" \
   "$REPO_ROOT/temp/fork-shell/inner.c" \
   "$REPO_ROOT/temp/fork-shell/filenest.c" \
   "$REPO_ROOT/temp/fork-shell/fileleaf.c" \
   "$REPO_ROOT/temp/fork-shell/deep.c" \
   "$REPO_ROOT/temp/fork-shell/big.c" \
   "$REPO_ROOT/temp/fork-shell/sink.c" \
   "$REPO_ROOT/temp/fork-shell/probe.c"; then
  echo "FAIL a suspend marker is still in the source"
  exit 1
fi
for request in forkable_kernel_request_fork forkable_kernel_pipe \
               forkable_kernel_dup2 forkable_kernel_request_wait \
               forkable_kernel_request_poll forkable_kernel_close \
               forkable_kernel_request_open forkable_kernel_lseek \
               forkable_kernel_request_unlink; do
  if ! grep -q "@$request(" child-transformed.ll; then
    echo "FAIL the kernel call $request is missing"
    exit 1
  fi
done
# Two stages on the first line and one on the second are programs from the path
# table, so the script runner hands the instance over.
if ! grep -q "call void @forkable_kernel_request_exec_path(" child-transformed.ll; then
  echo "FAIL a program stage does not hand the instance over"
  exit 1
fi
if ! grep -q "call void @forkable_kernel_request_exec_path(" shell-transformed.ll; then
  echo "FAIL the shell does not hand the instance over"
  exit 1
fi
if ! grep -q "call ptr @prog_child.coro" child-transformed.ll; then
  echo "FAIL the script runner is not a coroutine"
  exit 1
fi
if ! grep -q "call ptr @prog_shout.coro" shout-transformed.ll; then
  echo "FAIL the first program is not a coroutine"
  exit 1
fi
if ! grep -q "call ptr @prog_upper.coro" upper-transformed.ll; then
  echo "FAIL the second program is not a coroutine"
  exit 1
fi
if ! grep -q "call ptr @prog_suffix.coro" suffix-transformed.ll; then
  echo "FAIL the third program is not a coroutine"
  exit 1
fi
if ! grep -q "call ptr @prog_drain.coro" drain-transformed.ll; then
  echo "FAIL the draining program is not a coroutine"
  exit 1
fi
if ! grep -q "call ptr @prog_hold.coro" hold-transformed.ll; then
  echo "FAIL the waiting program is not a coroutine"
  exit 1
fi
if ! grep -q "call ptr @prog_spawn.coro" spawn-transformed.ll; then
  echo "FAIL the program that starts a program is not a coroutine"
  exit 1
fi
if ! grep -q "call void @forkable_kernel_request_exec_path(" spawn-transformed.ll; then
  echo "FAIL the nested exec was not lowered"
  exit 1
fi
if ! grep -q "call ptr @prog_inner.coro" inner-transformed.ll; then
  echo "FAIL the nested program is not a coroutine"
  exit 1
fi
if ! grep -q "call ptr @prog_filenest.coro" filenest-transformed.ll; then
  echo "FAIL the program that hands a file to a nested program is not a coroutine"
  exit 1
fi
if ! grep -q "call void @forkable_kernel_request_exec_path(" filenest-transformed.ll; then
  echo "FAIL the nested file exec was not lowered"
  exit 1
fi
if ! grep -q "call ptr @prog_fileleaf.coro" fileleaf-transformed.ll; then
  echo "FAIL the leaf program is not a coroutine"
  exit 1
fi
if ! grep -q "call void @forkable_kernel_request_exec_path(" fileleaf-transformed.ll; then
  echo "FAIL the fourth instance exec was not lowered"
  exit 1
fi
if ! grep -q "call ptr @prog_deep.coro" deep-transformed.ll; then
  echo "FAIL the fourth program is not a coroutine"
  exit 1
fi
if ! grep -q "call void @forkable_kernel_request_open(" deep-transformed.ll; then
  echo "FAIL the fourth instance open was not lowered to a request"
  exit 1
fi
if ! grep -q "call void @forkable_kernel_request_unlink(" deep-transformed.ll; then
  echo "FAIL the fourth instance unlink was not lowered to a request"
  exit 1
fi
if ! grep -q "forkable_kernel_lseek" fileleaf-transformed.ll; then
  echo "FAIL the leaf lseek was not lowered to the kernel"
  exit 1
fi
if ! grep -q "call void @forkable_kernel_request_open(" child-transformed.ll; then
  echo "FAIL open was not lowered to the kernel file table"
  exit 1
fi
if ! grep -q "forkable_kernel_lseek" child-transformed.ll; then
  echo "FAIL lseek was not lowered to the kernel file table"
  exit 1
fi
if ! grep -q "call void @forkable_kernel_request_unlink(" child-transformed.ll; then
  echo "FAIL unlink was not lowered to the kernel file table"
  exit 1
fi
# A program that another instance started cannot reach the name table, so its
# open and unlink must become requests too.
if ! grep -q "call void @forkable_kernel_request_open(" fileleaf-transformed.ll; then
  echo "FAIL the nested open was not lowered to a request"
  exit 1
fi
if ! grep -q "call void @forkable_kernel_request_unlink(" fileleaf-transformed.ll; then
  echo "FAIL the nested unlink was not lowered to a request"
  exit 1
fi
echo "PASS the script runner and all fourteen programs lowered from libc calls alone"

printf '{"type":"module"}\n' > package.json

# Every module can stop for an exec and every module carries relayed bytes, so
# the common export set is the same for all of them except the entry point.
SHELL_EXPORTS=_em_x11_shell_start,_em_x11_shell_status,_em_x11_shell_finish
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_exec_path,_forkable_kernel_exec_argc
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_exec_argv,_forkable_kernel_exec_envc
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_exec_env,_forkable_kernel_exec_fd_count
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_exec_fd,_forkable_kernel_exec_fd_mode
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_exec_fd_token
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_exec_slot
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_exec_slot_used
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_exec_slot_count
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_exec_slot_peak
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_exec_slot_path,_forkable_kernel_exec_slot_argc
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_exec_slot_argv
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_exec_slot_envc
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_exec_slot_env
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_exec_slot_fd_count
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_exec_slot_fd
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_exec_slot_fd_mode
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_exec_slot_fd_token
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_exec_slot_fd_offset
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_exec_slot_fd_file_size
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_attach_file_remote
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_host_file_read
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_host_file_write
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_host_file_hold
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_file_read_complete
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_file_write_complete
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_file_read_offset
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_file_write_offset
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_host_buffer,_forkable_kernel_host_read
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_host_write,_forkable_kernel_resume
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_wake_writer,_forkable_kernel_pipe_space
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_relay_stalls,_forkable_kernel_relay_wakes
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_enable_host_names
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_host_name,_forkable_kernel_open_flags
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_host_file_open
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_host_file_unlink
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_host_file_find
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_host_file_size
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_open_complete
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_open_local_complete
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_unlink_complete
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_wake_reader
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_register_host_reader
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_unregister_host_reader
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_host_wake_count
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_host_wake_token
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_host_wake_reset
SHELL_EXPORTS=$SHELL_EXPORTS,_forkable_kernel_exit

PROGRAM_EXPORTS=_em_x11_program_main,_em_x11_program_status
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_argument_block
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_argument_capacity
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_attach_relay
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_attach_relay_read
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_read_size,_forkable_kernel_read_address
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_read_token,_forkable_kernel_read_complete
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_write_size,_forkable_kernel_write_address
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_write_token,_forkable_kernel_write_complete
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_resume,_forkable_kernel_complete_exec
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_complete_exec_slot
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_exec_path,_forkable_kernel_exec_argc
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_exec_argv,_forkable_kernel_exec_envc
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_exec_env,_forkable_kernel_exec_fd_count
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_exec_fd,_forkable_kernel_exec_fd_mode
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_exec_fd_token
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_exec_slot
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_exec_slot_used
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_exec_slot_count
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_exec_slot_peak
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_exec_slot_path,_forkable_kernel_exec_slot_argc
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_exec_slot_argv
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_exec_slot_envc
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_exec_slot_env
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_exec_slot_fd_count
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_exec_slot_fd
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_exec_slot_fd_mode
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_exec_slot_fd_token
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_exec_slot_fd_offset
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_exec_slot_fd_file_size
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_attach_file_remote
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_host_file_read
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_host_file_write
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_host_file_hold
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_file_read_complete
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_file_write_complete
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_file_read_offset
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_file_write_offset
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_host_buffer,_forkable_kernel_host_read
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_host_write,_forkable_kernel_wake_writer
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_pipe_space
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_relay_stalls,_forkable_kernel_relay_wakes
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_enable_host_names
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_host_name,_forkable_kernel_open_flags
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_host_file_open
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_host_file_unlink
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_host_file_find
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_host_file_size
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_open_complete
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_open_local_complete
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_unlink_complete
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_wake_reader
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_register_host_reader
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_unregister_host_reader
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_host_wake_count
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_host_wake_token
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_host_wake_reset
PROGRAM_EXPORTS=$PROGRAM_EXPORTS,_forkable_kernel_exit

emcc shell-transformed.bc -o shell.mjs --no-entry \
  -sEXPORTED_FUNCTIONS="$SHELL_EXPORTS" \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8,UTF8ToString
for program in child shout upper suffix drain hold spawn inner filenest fileleaf deep big sink probe; do
  emcc "$program-transformed.bc" -o "$program.mjs" --no-entry \
    -sEXPORTED_FUNCTIONS="$PROGRAM_EXPORTS" \
    -sEXPORTED_RUNTIME_METHODS=HEAPU8,UTF8ToString
done

cp "$REPO_ROOT/temp/fork-shell/run.mjs" run.mjs
output=$("$NODE" run.mjs)
echo "$output"
case "$output" in
  *"shell script 1111111111"*) : ;;
  *) echo "FAIL expected shell script 1111111111"; exit 1 ;;
esac
case "$output" in
  *"fourth instance 15"*) : ;;
  *) echo "FAIL expected the fourth instance to report 15"; exit 1 ;;
esac
case "$output" in
  *"fourth park 1"*) : ;;
  *) echo "FAIL expected the fourth instance to park one relayed write"; exit 1 ;;
esac
peak=$(printf '%s\n' "$output" | sed -n 's/^exec slots peak //p')
if [ -z "$peak" ] || [ "$peak" -lt 7 ]; then
  echo "FAIL expected seven program stages out at the same time"
  exit 1
fi
relay=$(printf '%s\n' "$output" | sed -n 's/^relay waits \([0-9][0-9]*\) wakes \([0-9][0-9]*\)$/\1 \2/p')
set -- $relay
if [ "${1:-0}" -lt 1 ] || [ "${2:-0}" -lt 1 ]; then
  echo "FAIL expected a relayed write to park and then wake"
  exit 1
fi
echo "PASS the shell built every line with fork, execve, pipe, dup2, waitpid, poll, open, lseek and unlink"
