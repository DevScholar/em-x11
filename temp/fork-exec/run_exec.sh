#!/usr/bin/env bash
#
# run_exec.sh -- execve by replacing the image inside one module.
#
# prog_a writes its data segment and forks. The child asks the kernel to swap
# its image for the pristine copy and start prog_b there, while the parent keeps
# its own data and reaps the child through waitpid. The pass has to keep both
# programs as coroutines and route the exec through a kernel request.
#
# The parent reports its own counter in the hundreds digit and the child exit
# code in the tens and units, so one number shows both sides. The pristine
# counter is 0, prog_a writes 11, prog_b adds 7 and exits 207, and the parent
# reports 11 * 100 + 2 * 10 + 207 = 1327. A child that kept the parent data
# would exit 218 and report 1338.
#
# The second case builds the same program without forkable_kernel_init. There is no
# pristine copy, so the kernel must reject the exec and the child has to exit
# -1, which the parent sees as status byte 255 and reports as 1375.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-exec"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

build_and_run() {
  local host="$1"
  local dir="$2"
  rm -rf "$dir"
  mkdir -p "$dir"
  (
    cd "$dir"
    emcc -emit-llvm -c "$REPO_ROOT/temp/fork-exec/exec.c" -o exec.bc
    emcc -emit-llvm -c "$host" -o host.bc
    emcc -emit-llvm -c "$KERNEL" -o kernel.bc
    "$LLVM_LINK" exec.bc host.bc kernel.bc -o merged.bc
    "$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize merged.bc \
      -o transformed.bc
    "$LLVM_DIS" transformed.bc -o transformed.ll
    printf '{"type":"module"}\n' > package.json
    emcc transformed.bc -o exec.mjs
    cat > run.mjs <<'EOF'
import factory from './exec.mjs';
await factory();
EOF
    "$NODE" run.mjs
  )
}

rm -rf "$WORK"
mkdir -p "$WORK"

output=$(build_and_run "$REPO_ROOT/temp/fork-exec/host.c" "$WORK/init")
echo "$output"

for name in prog_a prog_b; do
  grep -q "define ptr @$name.coro" "$WORK/init/transformed.ll" \
    || { echo "FAIL $name was not turned into a coroutine"; exit 1; }
done
echo "PASS both programs kept a frame"

body=$(awk "/^define.*@prog_a[.]coro[(]/,/^}/" "$WORK/init/transformed.ll")
case "$body" in
  *"@forkable_kernel_request_exec"*) : ;;
  *) echo "FAIL prog_a lost its exec request"; exit 1 ;;
esac
case "$body" in
  *"@forkable_kernel_request_fork"*) : ;;
  *) echo "FAIL prog_a lost its fork request"; exit 1 ;;
esac
echo "PASS the child exec and the parent fork both use a kernel request"

# The private region table is what the kernel copies for a process, so the
# counter has to be listed there or the child would inherit the parent value.
grep -q 'ptr @program_counter, i32 4' "$WORK/init/transformed.ll" \
  || { echo "FAIL program_counter is not in the private region table"; exit 1; }
echo "PASS the counter is part of the per-process image"

case "$output" in
  *"exec parent 1327 execs 1"*) : ;;
  *) echo "FAIL expected exec parent 1327 execs 1"; exit 1 ;;
esac
case "$output" in
  *"parent 1338"*) echo "FAIL the child kept the parent data segment"; exit 1 ;;
esac
echo "PASS the child ran the replacement program on a fresh image and the parent kept its own"

output=$(build_and_run "$REPO_ROOT/temp/fork-exec/host_noinit.c" "$WORK/noinit")
echo "$output"
case "$output" in
  *"exec parent 1375 execs 1"*) : ;;
  *) echo "FAIL expected exec parent 1375 execs 1 without a pristine copy"; exit 1 ;;
esac
echo "PASS an exec without a pristine copy was rejected instead of running on the old image"
