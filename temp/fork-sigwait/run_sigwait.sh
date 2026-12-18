#!/usr/bin/env bash
#
# run_sigwait.sh -- sigwait and sigwaitinfo on blocked signals.
#
# The pass rewrites sigaction, sigprocmask, sigwait, sigwaitinfo, sigtimedwait,
# kill, fork and waitpid into kernel calls. The parent blocks SIGUSR1 and
# SIGCHLD, forks a child that sends SIGUSR1 and leaves with code 60, and takes
# the signal with sigwait. SIGCHLD is recorded even though no handler is
# installed, so the second take uses sigwaitinfo and fills a siginfo_t for the
# child exit. The last part blocks a real time number, sends it three times and
# takes it three times, which a queue of instances is what makes possible.
#
# Results
#   sigwait parent 0 child 2 number 10 pending 0 hits 0
#   sigwait info 17 signo 17 source 2 code 1 status 60
#   sigwait realtime 35 blocked 1 sent 3 member 1 takes 35 35 35 after 0 empty -1 errno 6
#   sigwait reaped 2 code 60
#   sigwait result 15

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PLUGIN="$REPO_ROOT/tools/fork-pass/forkable_coroutinize.so"
KERNEL="$REPO_ROOT/tools/fork-pass/kernel.c"
OPT="${EM_X11_FORK_OPT:-/workspace/llvm23-release/bin/opt}"
LLVM_LINK="$(dirname "$OPT")/llvm-link"
LLVM_DIS="$(dirname "$OPT")/llvm-dis"
WORK="${TMPDIR:-/tmp}/fork-sigwait"
NODE="${EM_X11_NODE:-/workspace/emsdk/node/24.19.0_64bit/bin/node}"

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-sigwait/sigwait.c" -o sigwait.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-sigwait/host.c" -o host.bc
emcc -emit-llvm -c "$KERNEL" -o kernel.bc
"$LLVM_LINK" sigwait.bc host.bc kernel.bc -o merged.bc
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize merged.bc \
  -o transformed.bc
"$LLVM_DIS" transformed.bc -o transformed.ll

body=$(awk "/^define.*@prog_sigwait[.]coro[(]/,/^}/" transformed.ll)
for request in forkable_kernel_sigaction forkable_kernel_sigprocmask \
               forkable_kernel_request_sigwait forkable_kernel_kill; do
  case "$body" in
    *"@$request"*) : ;;
    *) echo "FAIL the kernel call $request is missing"; exit 1 ;;
  esac
done
for call in "call i32 @sigwait(" "call i32 @sigwaitinfo(" \
            "call i32 @sigtimedwait("; do
  if grep -q "$call" transformed.ll; then
    echo "FAIL a libc call survived the pass, $call"
    exit 1
  fi
done
echo "PASS sigwait and sigwaitinfo became park requests and a result"

printf '{"type":"module"}\n' > package.json
emcc transformed.bc -o sigwait.mjs

cat > run.mjs <<'EOF'
import factory from './sigwait.mjs';
await factory();
EOF

output=$("$NODE" run.mjs)
echo "$output"
case "$output" in
  *"sigwait parent 0 child 2 number 10 pending 0 hits 0"*) : ;;
  *) echo "FAIL expected sigwait parent 0 child 2 number 10 pending 0 hits 0"; exit 1 ;;
esac
case "$output" in
  *"sigwait info 17 signo 17 source 2 code 1 status 60"*) : ;;
  *) echo "FAIL expected sigwait info 17 signo 17 source 2 code 1 status 60"; exit 1 ;;
esac
case "$output" in
  *"sigwait realtime "*" blocked 1 sent 3 member 1 takes "*" "*" "*" after 0 empty -1 errno 6"*) : ;;
  *) echo "FAIL expected three real time takes of one number"; exit 1 ;;
esac
case "$output" in
  *"sigwait reaped 2 code 60"*) : ;;
  *) echo "FAIL expected sigwait reaped 2 code 60"; exit 1 ;;
esac
case "$output" in
  *"sigwait result 15"*) : ;;
  *) echo "FAIL expected sigwait result 15"; exit 1 ;;
esac
echo "PASS sigwait took a signal without its handler and sigwaitinfo named the child"
echo "PASS three real time sends stayed three takes and the fourth check got EAGAIN"
