#!/usr/bin/env bash
#
# run_accept.sh -- the fork acceptance entry.
#
# The team acceptance for real fork is one compiled program that calls fork,
# pipe and waitpid, where the child exits with a chosen code and the parent reads
# both the status and the pipe bytes. This script builds that program with the
# plugin, runs it headless under node, prints the raw output and checks the four
# results the acceptance asks for.
#
# Usage, from anywhere
#   bash temp/fork-accept/run_accept.sh
#
# The toolchain comes from EM_X11_FORK_OPT and EM_X11_NODE when they are set, and
# from the paths this sandbox uses otherwise.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-accept"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-accept/accept.c" -o accept.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-accept/host.c" -o host.bc
emcc -emit-llvm -c "$KERNEL" -o kernel.bc
"$LLVM_LINK" accept.bc host.bc kernel.bc -o merged.bc
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize merged.bc \
  -o transformed.bc
"$LLVM_DIS" transformed.bc -o transformed.ll

grep -q "define ptr @accept_main.coro" transformed.ll \
  || { echo "FAIL accept_main was not turned into a coroutine"; exit 1; }
body=$(awk "/^define.*@accept_main[.]coro[(]/,/^}/" transformed.ll)
for request in forkable_kernel_pipe forkable_kernel_close \
               forkable_kernel_request_read forkable_kernel_request_write \
               forkable_kernel_request_wait; do
  case "$body" in
    *"@$request"*) : ;;
    *) echo "FAIL the kernel call $request is missing"; exit 1 ;;
  esac
done
for call in "call i32 @pipe(" "call i32 @fork(" "call i32 @waitpid("; do
  if grep -q "$call" transformed.ll; then
    echo "FAIL a libc call survived the pass, $call"
    exit 1
  fi
done
echo "PASS fork, pipe, read, write and waitpid became kernel calls"

printf '{"type":"module"}\n' > package.json
emcc transformed.bc -o accept.mjs

cat > run.mjs <<'EOF'
import factory from './accept.mjs';
await factory();
EOF

output=$("$NODE" run.mjs)
echo "$output"

exited=$(awk '/accept child exited/ {print $4}' <<<"$output")
code=$(awk '/accept child exited/ {print $6}' <<<"$output")
bytes=$(awk '/accept pipe bytes/ {print $4}' <<<"$output")
wanted=$(awk '/accept pipe bytes/ {print $6}' <<<"$output")
text=$(awk '/accept pipe text/ {sub(/^accept pipe text /, ""); print}' <<<"$output")

if [ "$exited" != "1" ]; then
  echo "FAIL the wait status does not say the child exited"
  exit 1
fi
if [ "$code" != "42" ]; then
  echo "FAIL the child exit code is $code, expected 42"
  exit 1
fi
echo "PASS the parent read exit code $code through waitpid"

if [ "$bytes" != "$wanted" ]; then
  echo "FAIL the parent read $bytes pipe bytes, expected $wanted"
  exit 1
fi
if [ "$text" != "EMX11 fork acceptance" ]; then
  echo "FAIL the pipe text is $text"
  exit 1
fi
echo "PASS the parent read the whole pipe payload, $bytes bytes"
