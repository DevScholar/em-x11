#!/usr/bin/env bash
#
# run_grow.sh -- what a forked child does with the break.
#
# The kernel copies the libc static span and the arena for every process, but the
# break is not part of either copy and sbrk cannot shrink. This probe allocates
# a base block before the fork, then both processes allocate 512 KiB. It checks
# three things. The parent block keeps its own bytes while the child runs. The
# child block does not overlap the parent block. The arena overflow flag is set
# once the child break grows past the 1 MiB stride.
#
# The first version of this probe read the run result as the child code. The run
# returns the root process result, and the child code is a byte, so the offset
# wrapped above 1 MiB. The parent now records the child code from waitpid and the
# probe reports the offset in 8 KiB units.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-grow"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-grow/grow.c" -o grow.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-grow/host.c" -o host.bc
emcc -emit-llvm -c "$KERNEL" -o kernel.bc
"$LLVM_LINK" grow.bc host.bc kernel.bc -o merged.bc
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize merged.bc -o transformed.bc
"$LLVM_DIS" transformed.bc -o transformed.ll

grep -q "define ptr @grow_probe.coro" transformed.ll \
  || { echo "FAIL the grow probe was not turned into a coroutine"; exit 1; }
body=$(awk "/^define.*@grow_probe[.]coro[(]/,/^}/" transformed.ll)
case "$body" in
  *"@forkable_kernel_request_wait"*) : ;;
  *) echo "FAIL the grow probe lost its wait request"; exit 1 ;;
esac
echo "PASS the grow probe kept a frame and a wait request"

printf '{"type":"module"}\n' > package.json
emcc transformed.bc -o grow.mjs

cat > run.mjs <<'EOF'
import factory from './grow.mjs';
await factory();
EOF

output=$("$NODE" run.mjs)
echo "$output"

base=$(awk '/grow offsets/ {print $4}' <<<"$output")
parent=$(awk '/grow offsets/ {print $6}' <<<"$output")
child=$(awk '/grow offsets/ {print $8}' <<<"$output")
leak=$(awk '/grow parent leak/ {print $4}' <<<"$output")
overflow=$(awk '/grow limit/ {print $5}' <<<"$output")

if [ "$leak" != "255" ]; then
  echo "FAIL the child wrote inside the parent block at unit $leak"
  exit 1
fi
echo "PASS the parent block at $parent kept its bytes while the child ran"

expected=$(( parent + 512 * 1024 - 16 ))
if [ "$child" != "$expected" ]; then
  echo "FAIL the child block is at $child, expected $expected from the parent break"
  exit 1
fi
echo "PASS the child chunk header sits at $child, 16 bytes inside the parent block tail, and its payload starts at the parent break"

if [ "$overflow" != "1" ]; then
  echo "FAIL the child break past the stride did not set the overflow flag"
  exit 1
fi
echo "PASS the child break grew past the stride and set the overflow flag"

echo "measured base $base parent $parent child $child"
