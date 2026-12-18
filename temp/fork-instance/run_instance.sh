#!/usr/bin/env bash
#
# run_instance.sh -- exec into a second wasm instance by path.
#
# The parent module runs prog_a, which forks. The child frame asks the kernel to
# run the program at `/bin/prog_b` somewhere else. The kernel copies the path,
# the arguments and the environment out of the parent image and hands the turn
# back to the host. The host looks the path up in its module table, starts the
# second module, writes the same strings into that instance's start block and
# runs its program. The exit code goes back to the parent kernel, which finishes
# the waitpid.
#
# The child builds its exit code from its start state. The path is 11 bytes, the
# arguments are 6 and 5 bytes, the environment is 9 bytes, so the score is 31
# and the child exits 231. The parent reports 11 * 100 + 2 * 10 + 231 = 1351.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-instance"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-instance/parent.c" -o parent.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-instance/child.c" -o child.bc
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

grep -q "define ptr @prog_a.coro" parent-transformed.ll \
  || { echo "FAIL prog_a was not turned into a coroutine"; exit 1; }
body=$(awk "/^define.*@prog_a[.]coro[(]/,/^}/" parent-transformed.ll)
case "$body" in
  *"@forkable_kernel_request_exec_path(ptr"*) : ;;
  *) echo "FAIL prog_a lost its path exec request"; exit 1 ;;
esac
case "$body" in
  *"@forkable_kernel_request_exec(ptr"*)
    echo "FAIL prog_a used the image swap request instead of the instance request"
    exit 1 ;;
  *) : ;;
esac
case "$body" in
  *"@forkable_kernel_request_fork"*) : ;;
  *) echo "FAIL prog_a lost its fork request"; exit 1 ;;
esac
echo "PASS the child asked for a path, an argument vector and an environment"

grep -q "define ptr @prog_b.coro" child-transformed.ll \
  || { echo "FAIL prog_b was not turned into a coroutine"; exit 1; }
if grep -q "call void @forkable_kernel_request_exec" child-transformed.ll; then
  echo "FAIL the second module calls an exec request"
  exit 1
fi
echo "PASS the second module is a plain program with its own frame"

printf '{"type":"module"}\n' > package.json
emcc parent-transformed.bc -o parent.mjs --no-entry \
  -sEXPORTED_FUNCTIONS=_em_x11_exec_start,_em_x11_exec_status,_em_x11_exec_finish,_forkable_kernel_exec_path,_forkable_kernel_exec_argc,_forkable_kernel_exec_argv,_forkable_kernel_exec_envc,_forkable_kernel_exec_env \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8,UTF8ToString
emcc child-transformed.bc -o child.mjs --no-entry \
  -sEXPORTED_FUNCTIONS=_em_x11_child_main,_forkable_kernel_argument_block,_forkable_kernel_argument_capacity \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8

cp "$REPO_ROOT/temp/fork-instance/run.mjs" run.mjs
output=$("$NODE" run.mjs)
echo "$output"

expected="exec path parent 1351 child 231 program /bin/prog_b args prog_b,alpha env MODE=test"
case "$output" in
  *"$expected"*) : ;;
  *) echo "FAIL expected $expected"; exit 1 ;;
esac
case "$output" in
  *"parent 1375"*) echo "FAIL the new program did not get its start state"; exit 1 ;;
esac
echo "PASS the program read its path, arguments and environment from the new instance"
