#!/usr/bin/env bash
#
# run_bound.sh -- can a linker level memory cap bound one process.
#
# The kernel keeps one break for the whole instance and copies the arena from
# __heap_base to that break for every process, up to 1 MiB. A process that
# allocates after a fork pushes the break past that stride and the next fork is
# refused. The question here is whether a linker flag can bound a process rather
# than the instance. The same bitcode is linked with six memory settings, and
# each run reports the static end, the bytes each process can allocate, the break
# it reaches and what the second fork answers.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-bound"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-bound/bound.c" -o bound.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-bound/host.c" -o host.bc
emcc -emit-llvm -c "$KERNEL" -o kernel.bc
"$LLVM_LINK" bound.bc host.bc kernel.bc -o merged.bc
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize merged.bc \
  -o transformed.bc
"$LLVM_DIS" transformed.bc -o transformed.ll

grep -q "define ptr @bound_main.coro" transformed.ll \
  || { echo "FAIL bound_main was not turned into a coroutine"; exit 1; }
echo "PASS the bound probe kept a coroutine frame"

printf '{"type":"module"}\n' > package.json

run_config() {
  local name=$1
  shift
  local dir="cfg-$name"
  mkdir -p "$dir"
  if ! emcc transformed.bc "$@" -o "$dir/bound.mjs" > "$dir/build.log" 2>&1; then
    echo "bound $name build failed"
    grep -m1 "initial memory too small" "$dir/build.log" | sed 's/^/    /' || true
    return 0
  fi
  printf '{"type":"module"}\n' > "$dir/package.json"
  cat > "$dir/run.mjs" <<'EOF'
import factory from './bound.mjs';
await factory();
EOF
  if "$NODE" "$dir/run.mjs" > "$dir/output.txt" 2>&1; then
    :
  else
    head -1 "$dir/output.txt" > "$dir/error.txt"
  fi
}

run_config default
run_config fixed16 -sINITIAL_MEMORY=16MB -sMAXIMUM_MEMORY=16MB -sABORTING_MALLOC=0
run_config fixed12 -sINITIAL_MEMORY=12MB -sMAXIMUM_MEMORY=12MB -sABORTING_MALLOC=0
run_config fixed10 -sINITIAL_MEMORY=10MB -sMAXIMUM_MEMORY=10MB -sABORTING_MALLOC=0
run_config min8 -sINITIAL_MEMORY=8MB -sMAXIMUM_MEMORY=8MB
run_config growth10 -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=10MB -sMAXIMUM_MEMORY=64MB

field() {
  awk -v key="$2" '$1 == "bound" && $2 == key {print $4}' "$1"
}

printf '%-10s %-12s %-10s %-10s %-10s %-6s %-5s\n' \
  config static child parent brk fork errno
for name in default fixed16 fixed12 fixed10 min8 growth10; do
  dir="cfg-$name"
  if [ -f "$dir/error.txt" ]; then
    printf '%-10s %-12s %s\n' "$name" "abort" "$(head -c 60 "$dir/error.txt")"
    continue
  fi
  if [ ! -f "$dir/output.txt" ] || [ ! -s "$dir/output.txt" ]; then
    printf '%-10s build failed\n' "$name"
    continue
  fi
  static=$(awk '$1 == "bound" && $2 == "static" {print $4}' "$dir/output.txt")
  child=$(awk '$1 == "bound" && $2 == "child" {print $4}' "$dir/output.txt")
  parent=$(awk '$1 == "bound" && $2 == "parent" {print $4}' "$dir/output.txt")
  brk=$(awk '$1 == "bound" && $2 == "parent" {print $6}' "$dir/output.txt")
  fork=$(awk '$1 == "bound" && $2 == "second" {print $4}' "$dir/output.txt")
  errno=$(awk '$1 == "bound" && $2 == "second" {print $6}' "$dir/output.txt")
  printf '%-10s %-12s %-10s %-10s %-10s %-6s %-5s\n' \
    "$name" "$static" "$child" "$parent" "$brk" "$fork" "$errno"
done

for name in fixed16 fixed12 growth10; do
  brk=$(awk '$1 == "bound" && $2 == "parent" {print $6}' "cfg-$name/output.txt")
  fork=$(awk '$1 == "bound" && $2 == "second" {print $4}' "cfg-$name/output.txt")
  errno=$(awk '$1 == "bound" && $2 == "second" {print $6}' "cfg-$name/output.txt")
  if [ "$fork" != "-1" ] || [ "$errno" != "48" ]; then
    echo "FAIL $name did not refuse the fork after the break passed the stride"
    exit 1
  fi
  if [ "$brk" -le 1048576 ]; then
    echo "FAIL $name reached only $brk, so the stride is not what refused"
    exit 1
  fi
done
echo "PASS every cap above the stride still refuses the fork with ENOMEM 48"

brk=$(awk '$1 == "bound" && $2 == "parent" {print $6}' cfg-fixed10/output.txt)
fork=$(awk '$1 == "bound" && $2 == "second" {print $4}' cfg-fixed10/output.txt)
if [ "$brk" -ge 1048576 ] || [ "$fork" -le 0 ]; then
  echo "FAIL fixed10 did not keep the break under the stride"
  exit 1
fi
child=$(awk '$1 == "bound" && $2 == "child" {print $4}' cfg-fixed10/output.txt)
static=$(awk '$1 == "bound" && $2 == "static" {print $4}' cfg-fixed10/output.txt)
echo "PASS a 10 MiB cap keeps the break at $brk and the fork works, but the whole instance has $child bytes of heap above the $static byte static data, and the parent got 0"

# The static end is the kernel tables plus the program, so it moves when the
# kernel state grows. The check reads the number the linker reports and only
# refuses a drop below the floor that was measured before the exit state.
if ! grep -q "initial memory too small" cfg-min8/build.log; then
  echo "FAIL the 8 MiB build did not fail on the static data size"
  exit 1
fi
needed=$(grep -o "initial memory too small, [0-9]* bytes needed" cfg-min8/build.log \
  | grep -o "[0-9]*")
if [ "$needed" -lt 10278784 ]; then
  echo "FAIL the static data fell to $needed bytes, below the 10278784 floor"
  exit 1
fi
echo "PASS the static data needs $needed bytes, so no cap below it links"
