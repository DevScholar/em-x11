#!/usr/bin/env bash
#
# run_accept.sh -- the fork acceptance entry.
#
# The team acceptance for real fork is one compiled program that calls fork,
# pipe and waitpid, where the child ends through exit with a chosen code and the
# parent reads both the status and the pipe bytes. The same program also exits
# from its root and from a helper two frames deep in a second child, and this
# round adds three more cases. One child leaves with a full stdio buffer through
# `exit`, one leaves with the same buffer through `_exit`, and one child exit is
# reported to a parent that installed a SIGCHLD handler. One case covers the
# exit callbacks, a parent that registers two `atexit` handlers and one
# `__cxa_atexit` handler, then three children that leave through `exit`,
# `exit` and `_exit`, with the parent registration count read after each child.
# The last case is a helper that returns nothing, which is a frame now, so its
# `exit` ends only the child and the run is a separate node invocation. This
# round adds a case whose helpers return i64, double and pointer values, with a
# void writer beside them. One more case installs a SIGCHLD handler, blocks the
# signal around two child exits and reads the pending bit back with sigpending,
# so the pending mask and both wait results are visible in one run. This round
# adds a case with no SIGCHLD handler at all, where sigwait takes the pending
# bit of one child exit and sigwaitinfo fills a siginfo_t from the second. The
# last case is the timed form, one call that waits with no limit and two that
# report EAGAIN, one without a wait and one after a ten millisecond deadline.
# This round adds a child that stops itself and resumes, taken with WUNTRACED
# and WCONTINUED, two waitid calls that report an exit through siginfo_t, and a
# WNOWAIT call that leaves its child for the waitpid behind it. This round adds
# the kill boundary and the sleep behind a deadline. A stopped child is killed
# with SIGKILL after its stop status was taken, and a second one before it was
# taken, so both waits have to report a signal death instead of a stop. A third
# child reports the same kill through waitid, and the case also checks that
# SIGKILL cannot be caught or blocked and that a reaped pid answers ESRCH. The
# sleep case times a 25 millisecond sigtimedwait that finds nothing, so the
# kernel asks the embedder for the remaining time instead of spinning, and the
# run prints the pass count and the sleep call count.
#
# This round adds two roots whose return type is wider than a status byte, one
# i64 and one double, with the whole 64 bit word read back beside the status
# byte, and a noreturn frame called through its driver directly, with no kernel
# turn in between. That last case is the one that resumed a frame after it had
# ended, so it runs alone in its own node invocation. The end marker now carries
# the exit code of the frame that parked, so the unwound chain ends with the code
# the deepest frame asked for, and the case reads it from the node exit status.
# The same program is built a second time with the host that calls the probe
# through a pointer. That site used to stop strict mode, because an indirect
# call gave the pass no target to park on. The candidate table now gives the
# site its targets, each one gets a trampoline, and the caller parks at the
# call, so strict mode builds the module and the unwound chain keeps the code.
# One more case calls a worker through a pointer inside a kernel run, and the
# worker forks, so the parent branch of the same frame has to run and reap the
# child. That is the case a dispatch that only started the callee cannot pass.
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
NODE="${EM_X11_NODE:-/workspace/env/emsdk/node/22.16.0_64bit/bin/node}"
# The code the noreturn helper asks for, mirrored from accept.c.
DEAD_END_CODE=70

rm -rf "$WORK"
mkdir -p "$WORK"
cd "$WORK"

emcc -emit-llvm -c "$REPO_ROOT/temp/fork-accept/accept.c" -o accept.bc
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-accept/host.c" -o host.bc
emcc -emit-llvm -c -DFORKABLE_HOST_SLEEP "$KERNEL" -o kernel.bc
"$LLVM_LINK" accept.bc host.bc kernel.bc -o merged.bc
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize merged.bc \
  -o transformed.bc 2>&1 | tee pass.log
"$LLVM_DIS" transformed.bc -o transformed.ll

grep -q "define ptr @accept_main.coro" transformed.ll \
  || { echo "FAIL accept_main was not turned into a coroutine"; exit 1; }
grep -q "define ptr @accept_root_main.coro" transformed.ll \
  || { echo "FAIL accept_root_main was not turned into a coroutine"; exit 1; }
grep -q "define ptr @accept_nested_main.coro" transformed.ll \
  || { echo "FAIL accept_nested_main was not turned into a coroutine"; exit 1; }
grep -q "define ptr @accept_flush_main.coro" transformed.ll \
  || { echo "FAIL accept_flush_main was not turned into a coroutine"; exit 1; }
grep -q "define ptr @accept_sigchld_main.coro" transformed.ll \
  || { echo "FAIL accept_sigchld_main was not turned into a coroutine"; exit 1; }
grep -q "define ptr @accept_sigchld_pending_main.coro" transformed.ll \
  || { echo "FAIL accept_sigchld_pending_main was not turned into a coroutine"; exit 1; }
grep -q "define ptr @accept_sigwait_main.coro" transformed.ll \
  || { echo "FAIL accept_sigwait_main was not turned into a coroutine"; exit 1; }
grep -q "define ptr @accept_sigtimedwait_main.coro" transformed.ll \
  || { echo "FAIL accept_sigtimedwait_main was not turned into a coroutine"; exit 1; }
grep -q "define ptr @accept_waitid_main.coro" transformed.ll \
  || { echo "FAIL accept_waitid_main was not turned into a coroutine"; exit 1; }
grep -q "define ptr @accept_siginfo_main.coro" transformed.ll \
  || { echo "FAIL accept_siginfo_main was not turned into a coroutine"; exit 1; }
grep -q "define ptr @accept_group_main.coro" transformed.ll \
  || { echo "FAIL accept_group_main was not turned into a coroutine"; exit 1; }
grep -q "define ptr @accept_atexit_main.coro" transformed.ll \
  || { echo "FAIL accept_atexit_main was not turned into a coroutine"; exit 1; }
grep -q "define ptr @accept_void_main.coro" transformed.ll \
  || { echo "FAIL accept_void_main was not turned into a coroutine"; exit 1; }
grep -q "define ptr @accept_typed_main.coro" transformed.ll \
  || { echo "FAIL accept_typed_main was not turned into a coroutine"; exit 1; }
grep -q "define.*@accept_void_leave[.]coro[(]" transformed.ll \
  || { echo "FAIL the void helper was not turned into a coroutine"; exit 1; }
grep -q "define.*@accept_typed_fork_value[.]coro[(]" transformed.ll \
  || { echo "FAIL the i64 helper was not turned into a coroutine"; exit 1; }
grep -q "define.*@accept_typed_half[.]coro[(]" transformed.ll \
  || { echo "FAIL the double helper was not turned into a coroutine"; exit 1; }
grep -q "define.*@accept_typed_text[.]coro[(]" transformed.ll \
  || { echo "FAIL the pointer helper was not turned into a coroutine"; exit 1; }
grep -q "define.*@accept_typed_emit[.]coro[(]" transformed.ll \
  || { echo "FAIL the void writer was not turned into a coroutine"; exit 1; }
for signature in "define.*@accept_void_leave(" \
                 "define.*@accept_typed_fork_value(" \
                 "define.*@accept_typed_half(" \
                 "define.*@accept_typed_text(" \
                 "define.*@accept_typed_emit("; do
  grep -q "$signature" transformed.ll \
    || { echo "FAIL the driver signature is missing, $signature"; exit 1; }
done
grep -q "define ptr @accept_kill_main.coro" transformed.ll \
  || { echo "FAIL accept_kill_main was not turned into a coroutine"; exit 1; }
grep -q "define ptr @accept_sleep_main.coro" transformed.ll \
  || { echo "FAIL accept_sleep_main was not turned into a coroutine"; exit 1; }
grep -q "define ptr @accept_wide_main.coro" transformed.ll \
  || { echo "FAIL accept_wide_main was not turned into a coroutine"; exit 1; }
grep -q "define ptr @accept_double_main.coro" transformed.ll \
  || { echo "FAIL accept_double_main was not turned into a coroutine"; exit 1; }
grep -q "define ptr @accept_indirect_main.coro" transformed.ll \
  || { echo "FAIL accept_indirect_main was not turned into a coroutine"; exit 1; }
grep -q "define.*@accept_indirect_worker[.]coro[(]" transformed.ll \
  || { echo "FAIL the indirect worker was not turned into a coroutine"; exit 1; }
grep -q "define.*@accept_indirect_worker[(]" transformed.ll \
  || { echo "FAIL the indirect worker driver is missing"; exit 1; }
# The site has one candidate, so the dispatch compares the pointer against it
# and starts that candidate's coroutine from a trampoline. A body that kept the
# plain indirect call and no dispatch would satisfy neither name.
indirect_body=$(awk "/^define ptr @accept_indirect_main[.]coro[(]/,/^}/" transformed.ll)
case "$indirect_body" in
  *"@accept_indirect_worker"*) : ;;
  *) echo "FAIL the indirect site does not compare against its candidate"; exit 1 ;;
esac
case "$indirect_body" in
  *"@accept_indirect_worker.coro"*) : ;;
  *) echo "FAIL the indirect site does not call the candidate coroutine"; exit 1 ;;
esac
case "$indirect_body" in
  *"@accept_indirect_other.coro"*) : ;;
  *) echo "FAIL the indirect site does not build a trampoline for the second candidate"; exit 1 ;;
esac
echo "PASS the indirect site dispatches over its candidate table and parks the caller"
grep -q "define.*@accept_dead_end[.]coro[(]" transformed.ll \
  || { echo "FAIL the noreturn frame was not turned into a coroutine"; exit 1; }
grep -q "define.*@accept_dead_end[(]" transformed.ll \
  || { echo "FAIL the noreturn driver is missing"; exit 1; }
grep -q "define i32 @forkable_frame_ended" transformed.ll \
  || { echo "FAIL the end marker accessor is missing"; exit 1; }
grep -q "define i64 @forkable_frame_result_wide" transformed.ll \
  || { echo "FAIL the wide result accessor is missing"; exit 1; }
body=$(awk "/^define.*@accept_main[.]coro[(]/,/^}/" transformed.ll)
for request in forkable_kernel_pipe forkable_kernel_close \
               forkable_kernel_request_read forkable_kernel_request_write \
               forkable_kernel_request_wait forkable_kernel_request_exit; do
  case "$body" in
    *"@$request"*) : ;;
    *) echo "FAIL the kernel call $request is missing"; exit 1 ;;
  esac
done
# No libc process call survives now. The void helper used to keep `exit`, and
# this round moves it into a frame, so the check is a plain absence.
for call in "call i32 @pipe(" "call i32 @fork(" "call i32 @waitpid(" \
            "call void @_exit(" "call void @exit(" "call i32 @atexit(" \
            "call i32 @__cxa_atexit(" "call i32 @sigpending(" \
            "call i32 @sigwait(" "call i32 @sigwaitinfo(" \
            "call i32 @sigtimedwait(" "call i32 @waitid(" \
            "call i32 @sigreturn(" "call i32 @getpgrp(" "call i32 @setpgid(" \
            "call i32 @setsid(" "call i32 @kill("; do
  if grep -q "$call" transformed.ll; then
    echo "FAIL a libc call survived the pass, $call"
    exit 1
  fi
done
for name in accept_main accept_root_main accept_finish; do
  case "$(awk "/^define.*@$name[.]coro[(]/,/^}/" transformed.ll)" in
    *"@forkable_kernel_request_exit"*) : ;;
    *) echo "FAIL the exit call in $name was not lowered"; exit 1 ;;
  esac
done
case "$(awk "/^define.*@accept_nested_main[.]coro[(]/,/^}/" transformed.ll)" in
  *"@accept_finish.coro"*) : ;;
  *) echo "FAIL the nested child did not reach the exit helper through a frame"; exit 1 ;;
esac

# The flush flag is what separates the two names. `exit` asks for 1 and `_exit`
# asks for 0, and both codes come from this program.
for request in "forkable_kernel_request_exit(i32 42, i32 1)" \
               "forkable_kernel_request_exit(i32 7, i32 0)" \
               "forkable_kernel_request_exit(i32 44, i32 1)" \
               "forkable_kernel_request_exit(i32 45, i32 0)" \
               "forkable_kernel_request_exit(i32 46, i32 1)" \
               "forkable_kernel_request_exit(i32 47, i32 1)" \
               "forkable_kernel_request_exit(i32 48, i32 0)" \
               "forkable_kernel_request_exit(i32 51, i32 1)" \
               "forkable_kernel_request_exit(i32 52, i32 1)" \
               "forkable_kernel_request_exit(i32 53, i32 1)" \
               "forkable_kernel_request_exit(i32 57, i32 1)" \
               "forkable_kernel_request_exit(i32 58, i32 1)" \
               "forkable_kernel_request_exit(i32 59, i32 1)"; do
  grep -q "$request" transformed.ll \
    || { echo "FAIL the exit request $request is missing"; exit 1; }
done
echo "PASS fork, pipe, read, write, waitpid and exit became kernel calls"
echo "PASS the exit requests carry the flush flag, 1 for exit and 0 for _exit"

# The two registration names are replaced in place, so the table the kernel runs
# on exit is the one the program filled.
atexit_body=$(awk "/^define.*@accept_atexit_main[.]coro[(]/,/^}/" transformed.ll)
for request in forkable_kernel_atexit forkable_kernel_cxa_atexit; do
  case "$atexit_body" in
    *"@$request"*) : ;;
    *) echo "FAIL the atexit registration $request is missing"; exit 1 ;;
  esac
done
echo "PASS both registration entry points became kernel calls"

# A helper used to be skipped when its return type was not i32, and the skip
# report was the evidence. The four non-i32 forms below are frames now, so the
# pass log must carry no skip at all.
if grep -q "skip " pass.log; then
  echo "FAIL the pass skipped a function, $(grep 'skip ' pass.log | head -1)"
  exit 1
fi
case "$(awk "/^define.*@accept_void_leave[.]coro[(]/,/^}/" transformed.ll)" in
  *"@forkable_kernel_request_exit"*) : ;;
  *) echo "FAIL the void helper did not lower its exit"; exit 1 ;;
esac
echo "PASS the pass skipped nothing and the void helper lowered its exit"

# A frame that ends on the exit suspend never stores done, so the driver has to
# read the end marker as well. Without it the loop resumed a coroutine that had
# already reached its final suspend, which is the case the direct call covers.
case "$(awk "/^define i64 @forkable_drive_frame[(]/,/^}/" transformed.ll)" in
  *"@forkable_frame_ended"*) : ;;
  *) echo "FAIL the driver does not read the end marker"; exit 1 ;;
esac
case "$(awk "/^define.*@accept_dead_end[.]coro[(]/,/^}/" transformed.ll)" in
  *"@forkable_kernel_request_exit"*) : ;;
  *) echo "FAIL the noreturn frame did not lower its exit"; exit 1 ;;
esac
case "$(awk "/^define.*@em_x11_fork_accept_noreturn_direct[.]coro[(]/,/^}/" transformed.ll)" in
  *"@forkable_frame_ended"*) : ;;
  *) echo "FAIL the caller trampoline does not read the end marker"; exit 1 ;;
esac
echo "PASS the driver stops on the end marker, the noreturn frame raised its exit request and its caller reads the marker"

printf '{"type":"module"}\n' > package.json
emcc transformed.bc -o accept.mjs \
  --js-library "$REPO_ROOT/temp/fork-accept/sleep_library.js"

cat > run.mjs <<'EOF'
import factory from './accept.mjs';
await factory({ arguments: process.argv.slice(2) });
EOF

output=$("$NODE" run.mjs)
echo "$output"

exited=$(awk '/accept child exited/ {print $4}' <<<"$output")
code=$(awk '/accept child exited/ {print $6}' <<<"$output")
bytes=$(awk '/accept pipe bytes/ {print $4}' <<<"$output")
wanted=$(awk '/accept pipe bytes/ {print $6}' <<<"$output")
text=$(awk '/accept pipe text/ {sub(/^accept pipe text /, ""); print}' <<<"$output")
root_exit=$(awk '/accept root exit run/ {print $5}' <<<"$output")
nested_run=$(awk '/accept nested exit run/ {print $5}' <<<"$output")
nested_reaped=$(awk '/accept nested exit run/ {print $7}' <<<"$output")
nested_code=$(awk '/accept nested exit run/ {print $9}' <<<"$output")
typed_run=$(awk '/accept typed run/ {print $4}' <<<"$output")
typed_wide=$(awk '/accept typed run/ {print $6}' <<<"$output")
typed_half=$(awk '/accept typed run/ {print $8}' <<<"$output")
typed_text=$(awk '/accept typed run/ {print $10}' <<<"$output")
typed_bytes=$(awk '/accept typed run/ {print $12}' <<<"$output")
flush_run=$(awk '/accept flush exit/ {print $5}' <<<"$output")
flush_reaped=$(awk '/accept flush exit/ {print $7}' <<<"$output")
flush_code=$(awk '/accept flush exit/ {print $9}' <<<"$output")
flush_bytes=$(awk '/accept flush exit/ {print $11}' <<<"$output")
flush_text=$(awk '/accept flush exit/ {sub(/^.* text /, ""); print}' <<<"$output")
drop_reaped=$(awk '/accept drop exit/ {print $5}' <<<"$output")
drop_code=$(awk '/accept drop exit/ {print $7}' <<<"$output")
drop_bytes=$(awk '/accept drop exit/ {print $9}' <<<"$output")
sigchld_run=$(awk '/accept sigchld exit/ {print $5}' <<<"$output")
sigchld_hits=$(awk '/accept sigchld exit/ {print $7}' <<<"$output")
sigchld_number=$(awk '/accept sigchld exit/ {print $9}' <<<"$output")
sigchld_reaped=$(awk '/accept sigchld exit/ {print $11}' <<<"$output")
sigchld_code=$(awk '/accept sigchld exit/ {print $13}' <<<"$output")

if [ "$exited" != "1" ]; then
  echo "FAIL the wait status does not say the child exited"
  exit 1
fi
if [ "$code" != "42" ]; then
  echo "FAIL the child exit code is $code, expected 42"
  exit 1
fi
echo "PASS the parent read exit code $code through waitpid"

if [ "$root_exit" != "7" ]; then
  echo "FAIL the root exit result is $root_exit, expected 7"
  exit 1
fi
echo "PASS an exit in the root ended the instance with code $root_exit"

if [ "$nested_run" != "0" ] || [ "$nested_reaped" != "2" ] ||
   [ "$nested_code" != "43" ]; then
  echo "FAIL the nested exit case reported run $nested_run child $nested_reaped code $nested_code"
  exit 1
fi
echo "PASS an exit two frames deep ended only the child, code $nested_code"

if [ "$typed_run" != "0" ] || [ "$typed_wide" != "1" ] ||
   [ "$typed_half" != "1" ] || [ "$typed_text" != "1" ] ||
   [ "$typed_bytes" != "5" ]; then
  echo "FAIL the typed return case reported run $typed_run wide $typed_wide half $typed_half text $typed_text bytes $typed_bytes"
  exit 1
fi
echo "PASS a 64 bit value, a double, a pointer and a void writer crossed their frames"

if [ "$bytes" != "$wanted" ]; then
  echo "FAIL the parent read $bytes pipe bytes, expected $wanted"
  exit 1
fi
if [ "$text" != "EMX11 fork acceptance" ]; then
  echo "FAIL the pipe text is $text"
  exit 1
fi
echo "PASS the parent read the whole pipe payload, $bytes bytes"

# exit flushes the buffered stream, _exit drops it, and both children leave with
# their own code, so the two byte counts are the whole difference.
if [ "$flush_run" != "0" ] || [ "$flush_reaped" != "2" ] ||
   [ "$flush_code" != "44" ] || [ "$flush_bytes" != "20" ] ||
   [ "$flush_text" != "accept flushed bytes" ]; then
  echo "FAIL the exit flush case reported run $flush_run child $flush_reaped code $flush_code bytes $flush_bytes text $flush_text"
  exit 1
fi
echo "PASS exit flushed $flush_bytes buffered bytes into the file before the child ended"
if [ "$drop_reaped" != "3" ] || [ "$drop_code" != "45" ] ||
   [ "$drop_bytes" != "0" ]; then
  echo "FAIL the _exit case reported child $drop_reaped code $drop_code bytes $drop_bytes"
  exit 1
fi
echo "PASS _exit left the buffer unflushed, $drop_bytes bytes in the file"

# The handler runs once with the number the kernel was given, and the wait keeps
# its child because the reap happens before the signal is queued.
if [ "$sigchld_run" != "0" ] || [ "$sigchld_hits" != "1" ] ||
   [ "$sigchld_number" != "17" ] || [ "$sigchld_reaped" != "2" ] ||
   [ "$sigchld_code" != "51" ]; then
  echo "FAIL the SIGCHLD case reported run $sigchld_run hits $sigchld_hits number $sigchld_number child $sigchld_reaped code $sigchld_code"
  exit 1
fi
echo "PASS the parent handler ran for SIGCHLD $sigchld_number and waitpid still reaped $sigchld_code"

# sigpending is retargeted without a suspend, so its kernel name has to be in the
# body that reads the pending mask back.
case "$(awk "/^define.*@accept_sigchld_pending_main[.]coro[(]/,/^}/" transformed.ll)" in
  *"@forkable_kernel_sigpending"*) : ;;
  *) echo "FAIL sigpending was not lowered in the pending case"; exit 1 ;;
esac
echo "PASS sigpending became a kernel call"

# Two exits under a blocked SIGCHLD leave one pending bit, both waits keep their
# result, and the handler runs once after the mask is restored.
sig_pending_run=$(awk '/accept sigchld pending/ {print $5}' <<<"$output")
sig_pending_install=$(awk '/accept sigchld pending/ {print $7}' <<<"$output")
sig_pending_block=$(awk '/accept sigchld pending/ {print $9}' <<<"$output")
sig_pending_masked=$(awk '/accept sigchld pending/ {print $11}' <<<"$output")
sig_pending_first=$(awk '/accept sigchld pending/ {print $13}' <<<"$output")
sig_pending_first_code=$(awk '/accept sigchld pending/ {print $15}' <<<"$output")
sig_pending_second=$(awk '/accept sigchld pending/ {print $17}' <<<"$output")
sig_pending_second_code=$(awk '/accept sigchld pending/ {print $19}' <<<"$output")
sig_pending_result=$(awk '/accept sigchld pending/ {print $21}' <<<"$output")
sig_pending_member=$(awk '/accept sigchld pending/ {print $23}' <<<"$output")
sig_pending_early=$(awk '/accept sigchld pending/ {print $25}' <<<"$output")
sig_pending_later=$(awk '/accept sigchld pending/ {print $27}' <<<"$output")
sig_pending_number=$(awk '/accept sigchld pending/ {print $29}' <<<"$output")
sig_pending_unblock=$(awk '/accept sigchld pending/ {print $31}' <<<"$output")
if [ "$sig_pending_run" != "0" ] || [ "$sig_pending_install" != "1" ] ||
   [ "$sig_pending_block" != "1" ] || [ "$sig_pending_masked" != "1" ] ||
   [ "$sig_pending_unblock" != "1" ]; then
  echo "FAIL the pending case reported run $sig_pending_run install $sig_pending_install block $sig_pending_block masked $sig_pending_masked unblock $sig_pending_unblock"
  exit 1
fi
if [ "$sig_pending_first" != "2" ] || [ "$sig_pending_first_code" != "52" ] ||
   [ "$sig_pending_second" != "3" ] || [ "$sig_pending_second_code" != "53" ]; then
  echo "FAIL the pending case reaped child $sig_pending_first code $sig_pending_first_code and child $sig_pending_second code $sig_pending_second_code"
  exit 1
fi
if [ "$sig_pending_result" != "0" ] || [ "$sig_pending_member" != "1" ]; then
  echo "FAIL sigpending returned $sig_pending_result with SIGCHLD member $sig_pending_member"
  exit 1
fi
if [ "$sig_pending_early" != "0" ] || [ "$sig_pending_later" != "1" ] ||
   [ "$sig_pending_number" != "17" ]; then
  echo "FAIL the pending handler reported early $sig_pending_early later $sig_pending_later number $sig_pending_number"
  exit 1
fi
echo "PASS two blocked exits left one pending SIGCHLD and both waits reaped their child"
echo "PASS the handler ran once with number $sig_pending_number after the mask was restored"

# sigwait and sigwaitinfo share one request, so both libc names have to be gone
# from the body and the kernel request has to be in their place.
case "$(awk "/^define.*@accept_sigwait_main[.]coro[(]/,/^}/" transformed.ll)" in
  *"@forkable_kernel_request_sigwait"*) : ;;
  *) echo "FAIL sigwait was not lowered in the sigwait case"; exit 1 ;;
esac
echo "PASS sigwait and sigwaitinfo became kernel calls"

# sigtimedwait shares that request. The call carries a timeout pointer the other
# two leave null, so the body has to name the request as well.
case "$(awk "/^define.*@accept_sigtimedwait_main[.]coro[(]/,/^}/" transformed.ll)" in
  *"@forkable_kernel_request_sigwait"*) : ;;
  *) echo "FAIL sigtimedwait was not lowered in the timed case"; exit 1 ;;
esac
echo "PASS sigtimedwait became the same kernel request"

# This case installs no handler, so the pending bit has to come from the kernel
# recording a blocked SIGCHLD. sigwait reports zero, stores 17 and clears the
# bit, and the wait still reaps the child with the code it chose. sigwaitinfo
# reports 17 as well, and its siginfo_t names the second child with CLD_EXITED
# and the code the child passed to exit.
sigwait_run=$(awk '/accept sigwait run/ {print $4}' <<<"$output")
sigwait_block=$(awk '/accept sigwait run/ {print $6}' <<<"$output")
sigwait_masked=$(awk '/accept sigwait run/ {print $8}' <<<"$output")
sigwait_before=$(awk '/accept sigwait run/ {print $10}' <<<"$output")
sigwait_result=$(awk '/accept sigwait run/ {print $12}' <<<"$output")
sigwait_number=$(awk '/accept sigwait run/ {print $14}' <<<"$output")
sigwait_after=$(awk '/accept sigwait run/ {print $16}' <<<"$output")
sigwait_first=$(awk '/accept sigwait run/ {print $18}' <<<"$output")
sigwait_first_code=$(awk '/accept sigwait run/ {print $20}' <<<"$output")
sigwait_info=$(awk '/accept sigwait run/ {print $22}' <<<"$output")
sigwait_signo=$(awk '/accept sigwait run/ {print $24}' <<<"$output")
sigwait_source=$(awk '/accept sigwait run/ {print $26}' <<<"$output")
sigwait_source_code=$(awk '/accept sigwait run/ {print $28}' <<<"$output")
sigwait_source_status=$(awk '/accept sigwait run/ {print $30}' <<<"$output")
sigwait_second=$(awk '/accept sigwait run/ {print $32}' <<<"$output")
sigwait_second_code=$(awk '/accept sigwait run/ {print $34}' <<<"$output")
sigwait_unblock=$(awk '/accept sigwait run/ {print $36}' <<<"$output")
if [ "$sigwait_run" != "0" ] || [ "$sigwait_block" != "1" ] ||
   [ "$sigwait_masked" != "1" ] || [ "$sigwait_unblock" != "1" ]; then
  echo "FAIL the sigwait case reported run $sigwait_run block $sigwait_block masked $sigwait_masked unblock $sigwait_unblock"
  exit 1
fi
if [ "$sigwait_before" != "0" ] || [ "$sigwait_result" != "0" ] ||
   [ "$sigwait_number" != "17" ] || [ "$sigwait_after" != "0" ]; then
  echo "FAIL sigwait reported before $sigwait_before result $sigwait_result number $sigwait_number after $sigwait_after"
  exit 1
fi
if [ "$sigwait_first" != "2" ] || [ "$sigwait_first_code" != "54" ] ||
   [ "$sigwait_second" != "3" ] || [ "$sigwait_second_code" != "55" ]; then
  echo "FAIL the sigwait case reaped child $sigwait_first code $sigwait_first_code and child $sigwait_second code $sigwait_second_code"
  exit 1
fi
if [ "$sigwait_info" != "17" ] || [ "$sigwait_signo" != "17" ] ||
   [ "$sigwait_source" != "3" ] || [ "$sigwait_source_code" != "1" ] ||
   [ "$sigwait_source_status" != "55" ]; then
  echo "FAIL sigwaitinfo reported $sigwait_info signo $sigwait_signo source $sigwait_source code $sigwait_source_code status $sigwait_source_status"
  exit 1
fi
echo "PASS sigwait took the pending SIGCHLD $sigwait_number with no handler and cleared the bit"
echo "PASS sigwaitinfo named child $sigwait_source with CLD_EXITED $sigwait_source_code status $sigwait_source_status"

# The timed form waits with no limit, then fails twice: once without a wait and
# once after the ten millisecond deadline. The elapsed reading is the caller
# clock, so a timeout that returned at once would show a small number.
timed_run=$(awk '/accept sigtimedwait run/ {print $4}' <<<"$output")
timed_block=$(awk '/accept sigtimedwait run/ {print $6}' <<<"$output")
timed_masked=$(awk '/accept sigtimedwait run/ {print $8}' <<<"$output")
timed_wait=$(awk '/accept sigtimedwait run/ {print $10}' <<<"$output")
timed_signo=$(awk '/accept sigtimedwait run/ {print $12}' <<<"$output")
timed_source=$(awk '/accept sigtimedwait run/ {print $14}' <<<"$output")
timed_code=$(awk '/accept sigtimedwait run/ {print $16}' <<<"$output")
timed_status=$(awk '/accept sigtimedwait run/ {print $18}' <<<"$output")
timed_child=$(awk '/accept sigtimedwait run/ {print $20}' <<<"$output")
timed_child_code=$(awk '/accept sigtimedwait run/ {print $22}' <<<"$output")
timed_zero=$(awk '/accept sigtimedwait run/ {print $24}' <<<"$output")
timed_zero_errno=$(awk '/accept sigtimedwait run/ {print $26}' <<<"$output")
timed_short=$(awk '/accept sigtimedwait run/ {print $28}' <<<"$output")
timed_short_errno=$(awk '/accept sigtimedwait run/ {print $30}' <<<"$output")
timed_elapsed=$(awk '/accept sigtimedwait run/ {print $32}' <<<"$output")
timed_unblock=$(awk '/accept sigtimedwait run/ {print $34}' <<<"$output")
if [ "$timed_run" != "0" ] || [ "$timed_block" != "1" ] ||
   [ "$timed_masked" != "1" ] || [ "$timed_unblock" != "1" ]; then
  echo "FAIL the timed case reported run $timed_run block $timed_block masked $timed_masked unblock $timed_unblock"
  exit 1
fi
if [ "$timed_wait" != "10" ] || [ "$timed_signo" != "10" ] ||
   [ "$timed_source" != "2" ] || [ "$timed_code" != "0" ] ||
   [ "$timed_status" != "0" ]; then
  echo "FAIL sigtimedwait returned $timed_wait signo $timed_signo source $timed_source code $timed_code status $timed_status"
  exit 1
fi
if [ "$timed_child" != "2" ] || [ "$timed_child_code" != "56" ]; then
  echo "FAIL the timed case reaped child $timed_child code $timed_child_code"
  exit 1
fi
if [ "$timed_zero" != "-1" ] || [ "$timed_zero_errno" != "6" ]; then
  echo "FAIL the zero timeout returned $timed_zero errno $timed_zero_errno"
  exit 1
fi
if [ "$timed_short" != "-1" ] || [ "$timed_short_errno" != "6" ]; then
  echo "FAIL the short timeout returned $timed_short errno $timed_short_errno"
  exit 1
fi
if [ "$timed_elapsed" -lt 5 ]; then
  echo "FAIL the short timeout returned after $timed_elapsed milliseconds"
  exit 1
fi
echo "PASS sigtimedwait waited for SIGUSR1 $timed_signo from pid $timed_source with code $timed_code"
echo "PASS the zero form and the ten millisecond form both reported EAGAIN, the second after $timed_elapsed ms"

# The stopped child case. A stop status carries 0x7f in the low byte and the
# signal above it, a resume is the single word 0xffff, and the two waitid calls
# report an exit through siginfo_t. The WNOWAIT call leaves the child behind for
# the waitpid that follows, and the call before it reaps, so that waitpid finds
# nothing and reports ECHILD.
case "$(awk "/^define.*@accept_waitid_main[.]coro[(]/,/^}/" transformed.ll)" in
  *"@forkable_kernel_request_waitid"*) : ;;
  *) echo "FAIL waitid was not lowered in the stopped child case"; exit 1 ;;
esac
echo "PASS waitid became a kernel request beside waitpid"
waitid_run=$(awk '/accept waitid run/ {print $4}' <<<"$output")
waitid_stop=$(awk '/accept waitid run/ {print $6}' <<<"$output")
waitid_status=$(awk '/accept waitid run/ {print $8}' <<<"$output")
waitid_stopped=$(awk '/accept waitid run/ {print $10}' <<<"$output")
waitid_stopsig=$(awk '/accept waitid run/ {print $12}' <<<"$output")
waitid_cont=$(awk '/accept waitid run/ {print $14}' <<<"$output")
waitid_contpid=$(awk '/accept waitid run/ {print $16}' <<<"$output")
waitid_contstatus=$(awk '/accept waitid run/ {print $18}' <<<"$output")
waitid_conterrno=$(awk '/accept waitid run/ {print $20}' <<<"$output")
waitid_final=$(awk '/accept waitid run/ {print $22}' <<<"$output")
waitid_finalcode=$(awk '/accept waitid run/ {print $24}' <<<"$output")
waitid_info=$(awk '/accept waitid run/ {print $26}' <<<"$output")
waitid_signo=$(awk '/accept waitid run/ {print $28}' <<<"$output")
waitid_infopid=$(awk '/accept waitid run/ {print $30}' <<<"$output")
waitid_code=$(awk '/accept waitid run/ {print $32}' <<<"$output")
waitid_statusinfo=$(awk '/accept waitid run/ {print $34}' <<<"$output")
waitid_reaped=$(awk '/accept waitid run/ {print $36}' <<<"$output")
waitid_reaperrno=$(awk '/accept waitid run/ {print $38}' <<<"$output")
waitid_nowait=$(awk '/accept waitid run/ {print $40}' <<<"$output")
waitid_nowaitpid=$(awk '/accept waitid run/ {print $42}' <<<"$output")
waitid_nowaitcode=$(awk '/accept waitid run/ {print $44}' <<<"$output")
waitid_nowaitstatus=$(awk '/accept waitid run/ {print $46}' <<<"$output")
waitid_nowaitreaped=$(awk '/accept waitid run/ {print $48}' <<<"$output")
if [ "$waitid_run" != "0" ] || [ "$waitid_stop" != "2" ] ||
   [ "$waitid_status" != "4991" ] || [ "$waitid_stopped" != "1" ] ||
   [ "$waitid_stopsig" != "19" ]; then
  echo "FAIL the stopped child reported run $waitid_run child $waitid_stop status $waitid_status stopped $waitid_stopped signal $waitid_stopsig"
  exit 1
fi
if [ "$waitid_cont" != "0" ] || [ "$waitid_contpid" != "2" ] ||
   [ "$waitid_contstatus" != "65535" ] || [ "$waitid_conterrno" != "0" ] ||
   [ "$waitid_final" != "2" ] ||
   [ "$waitid_finalcode" != "57" ]; then
  echo "FAIL the resumed child reported cont $waitid_cont child $waitid_contpid status $waitid_contstatus final $waitid_final code $waitid_finalcode"
  exit 1
fi
if [ "$waitid_info" != "0" ] || [ "$waitid_signo" != "17" ] ||
   [ "$waitid_infopid" != "3" ] || [ "$waitid_code" != "1" ] ||
   [ "$waitid_statusinfo" != "58" ]; then
  echo "FAIL waitid reported $waitid_info signo $waitid_signo child $waitid_infopid code $waitid_code status $waitid_statusinfo"
  exit 1
fi
if [ "$waitid_reaped" != "-1" ] || [ "$waitid_reaperrno" != "10" ]; then
  echo "FAIL the waitpid behind waitid reported $waitid_reaped errno $waitid_reaperrno"
  exit 1
fi
if [ "$waitid_nowait" != "0" ] || [ "$waitid_nowaitpid" != "4" ] ||
   [ "$waitid_nowaitcode" != "1" ] || [ "$waitid_nowaitstatus" != "59" ] ||
   [ "$waitid_nowaitreaped" != "4" ]; then
  echo "FAIL the WNOWAIT call reported $waitid_nowait child $waitid_nowaitpid code $waitid_nowaitcode status $waitid_nowaitstatus reaped $waitid_nowaitreaped"
  exit 1
fi
echo "PASS the stop of child $waitid_stop came back as status $waitid_status with signal $waitid_stopsig"
echo "PASS the resume came back as $waitid_contstatus and the child then exited with $waitid_finalcode"
echo "PASS waitid named child $waitid_infopid with code $waitid_code and status $waitid_statusinfo"
echo "PASS WNOWAIT left child $waitid_nowaitpid for the waitpid behind it"

# The three argument handler case. The structure must name the child exit, the
# frame must carry the kernel magic and the flags that asked for the form, and
# the sigreturn call must leave the handler mask in place, so SIGCHLD is still
# blocked after the handler returns while SIGUSR1 is not. A pointer the kernel
# did not build is refused with EINVAL.
siginfo_run=$(awk '/accept siginfo run/ {print $4}' <<<"$output")
siginfo_install=$(awk '/accept siginfo run/ {print $6}' <<<"$output")
siginfo_calls=$(awk '/accept siginfo run/ {print $8}' <<<"$output")
siginfo_signo=$(awk '/accept siginfo run/ {print $10}' <<<"$output")
siginfo_source=$(awk '/accept siginfo run/ {print $12}' <<<"$output")
siginfo_code=$(awk '/accept siginfo run/ {print $14}' <<<"$output")
siginfo_hstatus=$(awk '/accept siginfo run/ {print $16}' <<<"$output")
siginfo_frame=$(awk '/accept siginfo run/ {print $18}' <<<"$output")
siginfo_flags=$(awk '/accept siginfo run/ {print $20}' <<<"$output")
siginfo_null=$(awk '/accept siginfo run/ {print $22}' <<<"$output")
siginfo_sigret=$(awk '/accept siginfo run/ {print $24}' <<<"$output")
siginfo_chld=$(awk '/accept siginfo run/ {print $26}' <<<"$output")
siginfo_usr1=$(awk '/accept siginfo run/ {print $28}' <<<"$output")
siginfo_bad=$(awk '/accept siginfo run/ {print $30}' <<<"$output")
siginfo_baderrno=$(awk '/accept siginfo run/ {print $32}' <<<"$output")
siginfo_reaped=$(awk '/accept siginfo run/ {print $34}' <<<"$output")
siginfo_reapedcode=$(awk '/accept siginfo run/ {print $36}' <<<"$output")
if [ "$siginfo_run" != "0" ] || [ "$siginfo_install" != "1" ] ||
   [ "$siginfo_calls" != "1" ] || [ "$siginfo_signo" != "17" ] ||
   [ "$siginfo_source" != "2" ] || [ "$siginfo_code" != "1" ] ||
   [ "$siginfo_hstatus" != "61" ]; then
  echo "FAIL the three argument handler reported run $siginfo_run install $siginfo_install calls $siginfo_calls signo $siginfo_signo source $siginfo_source code $siginfo_code status $siginfo_hstatus"
  exit 1
fi
if [ "$siginfo_frame" != "1397311302" ] || [ "$siginfo_flags" != "268435460" ] ||
   [ "$siginfo_null" != "0" ] || [ "$siginfo_sigret" != "0" ]; then
  echo "FAIL the third argument reported frame $siginfo_frame flags $siginfo_flags null $siginfo_null sigret $siginfo_sigret"
  exit 1
fi
if [ "$siginfo_chld" != "1" ] || [ "$siginfo_usr1" != "0" ]; then
  echo "FAIL the mask after sigreturn reported SIGCHLD $siginfo_chld SIGUSR1 $siginfo_usr1"
  exit 1
fi
if [ "$siginfo_bad" != "-1" ] || [ "$siginfo_baderrno" != "28" ]; then
  echo "FAIL sigreturn on a foreign pointer reported $siginfo_bad errno $siginfo_baderrno"
  exit 1
fi
if [ "$siginfo_reaped" != "2" ] || [ "$siginfo_reapedcode" != "61" ]; then
  echo "FAIL the wait behind the handler reported $siginfo_reaped code $siginfo_reapedcode"
  exit 1
fi
echo "PASS the three argument handler read child $siginfo_source with code $siginfo_code and status $siginfo_hstatus"
echo "PASS sigreturn kept the handler mask, so SIGCHLD is still blocked and SIGUSR1 is not"

# The group and session case. The root is the leader of its own group and
# session, so setsid fails there with EPERM. The child that only inherited the
# group starts a session of its own, which makes the three calls agree. The
# second child gets a group of its own, and the signal sent to the negative pid
# reaches it through that group, which is what the waitid by group confirms.
group_run=$(awk '/accept group run/ {print $4}' <<<"$output")
group_pgrp=$(awk '/accept group run/ {print $6}' <<<"$output")
group_sid=$(awk '/accept group run/ {print $8}' <<<"$output")
group_self=$(awk '/accept group run/ {print $10}' <<<"$output")
group_rootsetsid=$(awk '/accept group run/ {print $12}' <<<"$output")
group_rooterrno=$(awk '/accept group run/ {print $14}' <<<"$output")
group_record=$(awk '/accept group run/ {print $16}' <<<"$output")
group_spid=$(awk '/accept group run/ {print $18}' <<<"$output")
group_spgrp=$(awk '/accept group run/ {print $20}' <<<"$output")
group_ssid=$(awk '/accept group run/ {print $22}' <<<"$output")
group_sreaped=$(awk '/accept group run/ {print $24}' <<<"$output")
group_child=$(awk '/accept group run/ {print $26}' <<<"$output")
group_setpgid=$(awk '/accept group run/ {print $28}' <<<"$output")
group_getpgid=$(awk '/accept group run/ {print $30}' <<<"$output")
group_kill=$(awk '/accept group run/ {print $32}' <<<"$output")
group_info=$(awk '/accept group run/ {print $34}' <<<"$output")
group_infopid=$(awk '/accept group run/ {print $36}' <<<"$output")
group_infocode=$(awk '/accept group run/ {print $38}' <<<"$output")
group_infostatus=$(awk '/accept group run/ {print $40}' <<<"$output")
group_reaped=$(awk '/accept group run/ {print $42}' <<<"$output")
group_reaperrno=$(awk '/accept group run/ {print $44}' <<<"$output")
if [ "$group_run" != "0" ] || [ "$group_pgrp" != "1" ] ||
   [ "$group_sid" != "1" ] || [ "$group_self" != "1" ] ||
   [ "$group_rootsetsid" != "-1" ] || [ "$group_rooterrno" != "1" ]; then
  echo "FAIL the root reported run $group_run pgrp $group_pgrp sid $group_sid self $group_self setsid $group_rootsetsid errno $group_rooterrno"
  exit 1
fi
if [ "$group_record" != "12" ] || [ "$group_spid" != "2" ] ||
   [ "$group_spgrp" != "2" ] || [ "$group_ssid" != "2" ] ||
   [ "$group_sreaped" != "2" ]; then
  echo "FAIL the session child reported record $group_record pid $group_spid pgrp $group_spgrp sid $group_ssid reaped $group_sreaped"
  exit 1
fi
if [ "$group_child" != "3" ] || [ "$group_setpgid" != "0" ] ||
   [ "$group_getpgid" != "3" ] || [ "$group_kill" != "0" ]; then
  echo "FAIL the group child reported child $group_child setpgid $group_setpgid getpgid $group_getpgid kill $group_kill"
  exit 1
fi
if [ "$group_info" != "0" ] || [ "$group_infopid" != "3" ] ||
   [ "$group_infocode" != "2" ] || [ "$group_infostatus" != "15" ]; then
  echo "FAIL waitid by group reported $group_info child $group_infopid code $group_infocode status $group_infostatus"
  exit 1
fi
if [ "$group_reaped" != "-1" ] || [ "$group_reaperrno" != "10" ]; then
  echo "FAIL the waitpid behind the group waitid reported $group_reaped errno $group_reaperrno"
  exit 1
fi
echo "PASS the root is group and session leader, so its setsid failed with EPERM"
echo "PASS child $group_spid started session and group $group_ssid of its own"
echo "PASS the signal to group $group_child reached the child, and waitid named it with code $group_infocode"

# The exit callbacks run newest first, only for the process that asked for the
# flush, and the parent registration count stays at three after every child, so
# a child run of the table does not clear what the parent registered.
atexit_run=$(awk '/accept atexit exit/ {print $5}' <<<"$output")
atexit_reaped=$(awk '/accept atexit exit/ {print $7}' <<<"$output")
atexit_code=$(awk '/accept atexit exit/ {print $9}' <<<"$output")
atexit_count_first=$(awk '/accept atexit exit/ {print $11}' <<<"$output")
atexit_again_reaped=$(awk '/accept atexit again/ {print $5}' <<<"$output")
atexit_again_code=$(awk '/accept atexit again/ {print $7}' <<<"$output")
atexit_count_again=$(awk '/accept atexit again/ {print $9}' <<<"$output")
atexit_drop_reaped=$(awk '/accept atexit drop/ {print $5}' <<<"$output")
atexit_drop_code=$(awk '/accept atexit drop/ {print $7}' <<<"$output")
atexit_count_drop=$(awk '/accept atexit drop/ {print $9}' <<<"$output")
if [ "$atexit_run" != "0" ] || [ "$atexit_reaped" != "2" ] ||
   [ "$atexit_code" != "46" ] || [ "$atexit_count_first" != "3" ]; then
  echo "FAIL the atexit case reported run $atexit_run child $atexit_reaped code $atexit_code count $atexit_count_first"
  exit 1
fi
if [ "$atexit_again_reaped" != "3" ] || [ "$atexit_again_code" != "47" ] ||
   [ "$atexit_count_again" != "3" ]; then
  echo "FAIL the second atexit child reported child $atexit_again_reaped code $atexit_again_code count $atexit_count_again"
  exit 1
fi
if [ "$atexit_drop_reaped" != "4" ] || [ "$atexit_drop_code" != "48" ] ||
   [ "$atexit_count_drop" != "3" ]; then
  echo "FAIL the _exit child reported child $atexit_drop_reaped code $atexit_drop_code count $atexit_count_drop"
  exit 1
fi
handler_order=$(grep '^accept atexit handler' <<<"$output" | tr '\n' '|')
expected_order="accept atexit handler argument 64 tag 61|accept atexit handler second tag 61|accept atexit handler first tag 61|accept atexit handler argument 64 tag 62|accept atexit handler second tag 62|accept atexit handler first tag 62|"
if [ "$handler_order" != "$expected_order" ]; then
  echo "FAIL the exit handlers ran as $handler_order"
  exit 1
fi
if grep -q 'accept atexit handler .* tag 63' <<<"$output"; then
  echo "FAIL a handler ran for the _exit child"
  exit 1
fi
echo "PASS both exit children ran three handlers newest first, the _exit child ran none"
echo "PASS the parent registration count stayed 3 after every child"

# The kill case names the signal table and the kill call, and the sleep case
# names the timed wait that parks on a deadline.
kill_body=$(awk "/^define.*@accept_kill_main[.]coro[(]/,/^}/" transformed.ll)
for request in forkable_kernel_signal forkable_kernel_kill \
               forkable_kernel_request_waitid; do
  case "$kill_body" in
    *"@$request"*) : ;;
    *) echo "FAIL the kernel call $request is missing from the kill case"; exit 1 ;;
  esac
done
case "$(awk "/^define.*@accept_sleep_main[.]coro[(]/,/^}/" transformed.ll)" in
  *"@forkable_kernel_request_sigwait"*) : ;;
  *) echo "FAIL sigtimedwait was not lowered in the sleep case"; exit 1 ;;
esac
echo "PASS the kill case reaches the signal table and the sleep case parks on the timed wait"

# The kill boundary. A child the parent has already seen stop keeps its stop
# status out of the way, so the kill has to arrive as a signal death, and a child
# whose stop status the parent has not taken has to lose that status to the kill.
# The waitid form reports the kill through its siginfo_t, the reaped pid answers
# ESRCH, and the uncatchable number is refused by a signal call and dropped by a
# mask.
kill_run=$(awk '/accept kill run/ {print $4}' <<<"$output")
kill_stop_pid=$(awk '/accept kill run/ {print $6}' <<<"$output")
kill_stopped=$(awk '/accept kill run/ {print $8}' <<<"$output")
kill_stopsig=$(awk '/accept kill run/ {print $10}' <<<"$output")
kill_result=$(awk '/accept kill run/ {print $12}' <<<"$output")
kill_pid=$(awk '/accept kill run/ {print $14}' <<<"$output")
kill_signaled=$(awk '/accept kill run/ {print $16}' <<<"$output")
kill_term=$(awk '/accept kill run/ {print $18}' <<<"$output")
kill_stopped_again=$(awk '/accept kill run/ {print $20}' <<<"$output")
kill_untaken=$(awk '/accept kill run/ {print $22}' <<<"$output")
kill_untaken_pid=$(awk '/accept kill run/ {print $24}' <<<"$output")
kill_untaken_sig=$(awk '/accept kill run/ {print $26}' <<<"$output")
kill_untaken_term=$(awk '/accept kill run/ {print $28}' <<<"$output")
kill_untaken_stopped=$(awk '/accept kill run/ {print $30}' <<<"$output")
kill_info=$(awk '/accept kill run/ {print $32}' <<<"$output")
kill_info_code=$(awk '/accept kill run/ {print $34}' <<<"$output")
kill_info_status=$(awk '/accept kill run/ {print $36}' <<<"$output")
kill_gone=$(awk '/accept kill run/ {print $38}' <<<"$output")
kill_gone_errno=$(awk '/accept kill run/ {print $40}' <<<"$output")
kill_install=$(awk '/accept kill run/ {print $42}' <<<"$output")
kill_install_errno=$(awk '/accept kill run/ {print $44}' <<<"$output")
kill_blocked=$(awk '/accept kill run/ {print $46}' <<<"$output")
kill_stop_blocked=$(awk '/accept kill run/ {print $48}' <<<"$output")
if [ "$kill_run" != "0" ] || [ "$kill_stop_pid" != "2" ] ||
   [ "$kill_stopped" != "1" ] || [ "$kill_stopsig" != "19" ] ||
   [ "$kill_result" != "0" ]; then
  echo "FAIL the stop before the kill reported run $kill_run child $kill_stop_pid stopped $kill_stopped signal $kill_stopsig kill $kill_result"
  exit 1
fi
if [ "$kill_pid" != "2" ] || [ "$kill_signaled" != "1" ] ||
   [ "$kill_term" != "9" ] || [ "$kill_stopped_again" != "0" ]; then
  echo "FAIL the kill after a taken stop reported child $kill_pid signaled $kill_signaled term $kill_term stopped $kill_stopped_again"
  exit 1
fi
if [ "$kill_untaken" != "0" ] || [ "$kill_untaken_pid" != "3" ] ||
   [ "$kill_untaken_sig" != "1" ] || [ "$kill_untaken_term" != "9" ] ||
   [ "$kill_untaken_stopped" != "0" ]; then
  echo "FAIL the kill with an untaken stop reported kill $kill_untaken child $kill_untaken_pid signaled $kill_untaken_sig term $kill_untaken_term stopped $kill_untaken_stopped"
  exit 1
fi
if [ "$kill_info" != "0" ] || [ "$kill_info_code" != "2" ] ||
   [ "$kill_info_status" != "9" ]; then
  echo "FAIL waitid on the killed child reported $kill_info code $kill_info_code status $kill_info_status"
  exit 1
fi
if [ "$kill_gone" != "-1" ] || [ "$kill_gone_errno" != "3" ]; then
  echo "FAIL the kill behind the reap reported $kill_gone errno $kill_gone_errno"
  exit 1
fi
if [ "$kill_install" != "-1" ] || [ "$kill_install_errno" != "28" ] ||
   [ "$kill_blocked" != "0" ] || [ "$kill_stop_blocked" != "0" ]; then
  echo "FAIL the uncatchable number reported install $kill_install errno $kill_install_errno blocked $kill_blocked stopblocked $kill_stop_blocked"
  exit 1
fi
echo "PASS a killed child reports signal $kill_term from waitpid, both with and without a stop status already taken"
echo "PASS waitid names the kill with CLD_KILLED $kill_info_code and status $kill_info_status, and the reaped pid answers ESRCH $kill_gone_errno"
echo "PASS SIGKILL cannot be caught or blocked, so signal reports $kill_install with EINVAL $kill_install_errno and the mask stays clear"

# The sleep case. The kernel counts its own passes and the sleep calls, so a spin
# shows up as a large pass count and the hook shows up as one call for the whole
# remaining span.
sleep_run=$(awk '/accept sleep run/ {print $4}' <<<"$output")
sleep_result=$(awk '/accept sleep run/ {print $6}' <<<"$output")
sleep_errno=$(awk '/accept sleep run/ {print $8}' <<<"$output")
sleep_elapsed=$(awk '/accept sleep run/ {print $10}' <<<"$output")
sleep_passes=$(awk '/accept sleep run/ {print $12}' <<<"$output")
sleep_calls=$(awk '/accept sleep run/ {print $14}' <<<"$output")
sleep_total=$(awk '/accept sleep run/ {print $16}' <<<"$output")
if [ "$sleep_run" != "0" ] || [ "$sleep_result" != "-1" ] ||
   [ "$sleep_errno" != "6" ]; then
  echo "FAIL the sleep case reported run $sleep_run result $sleep_result errno $sleep_errno"
  exit 1
fi
if [ "$sleep_elapsed" -lt 20 ]; then
  echo "FAIL the timed wait returned after $sleep_elapsed milliseconds"
  exit 1
fi
if [ "$sleep_calls" -lt 1 ] || [ "$sleep_passes" -gt 3 ]; then
  echo "FAIL the deadline loop made $sleep_passes passes and $sleep_calls sleep calls"
  exit 1
fi
if [ "$sleep_total" -lt 15 ]; then
  echo "FAIL the sleep hook was asked for $sleep_total milliseconds"
  exit 1
fi
echo "PASS the timed wait slept $sleep_total ms in $sleep_calls host call and returned after $sleep_elapsed ms in $sleep_passes passes"

# The void helper used to keep the libc exit and end the whole instance. It is a
# frame now, so its exit ends only the child and the kernel run returns 0 with
# the child code readable through waitpid.
void_output=$("$NODE" run.mjs void 2>&1)
void_run=$(awk '/accept void exit run/ {print $5}' <<<"$void_output")
void_child=$(awk '/accept void exit run/ {print $7}' <<<"$void_output")
void_code=$(awk '/accept void exit run/ {print $9}' <<<"$void_output")
case "$void_output" in
  *"accept void exit returned"*) : ;;
  *) echo "FAIL the void case did not return from the kernel run"; exit 1 ;;
esac
if [ "$void_run" != "0" ] || [ "$void_child" != "2" ] || [ "$void_code" != "9" ]; then
  echo "FAIL the void case reported run $void_run child $void_child code $void_code"
  exit 1
fi
echo "PASS the void helper ended only its child with code $void_code, and the run returned $void_run"

# A root whose return type is wider than a status byte. The kernel takes the
# whole 64 bit cell and narrows it once, so the run result is the low byte and
# the word readback still holds the high half. A result cut to the low half on
# the way out would report the same status and the wrong word, which is why
# both numbers are checked.
wide_run=$(awk '/accept wide root/ {print $5}' <<<"$output")
wide_word=$(awk '/accept wide root/ {print $7}' <<<"$output")
double_run=$(awk '/accept double root/ {print $5}' <<<"$output")
double_word=$(awk '/accept double root/ {print $7}' <<<"$output")
if [ "$wide_run" != "66" ] || [ "$wide_word" != "4294967362" ]; then
  echo "FAIL the i64 root reported run $wide_run word $wide_word"
  exit 1
fi
if [ "$double_run" != "67" ] || [ "$double_word" != "4294967363" ]; then
  echo "FAIL the double root reported run $double_run word $double_word"
  exit 1
fi
echo "PASS the i64 root returned $wide_word and the status byte is $wide_run"
echo "PASS the double root returned $double_word and the status byte is $double_run"

# The indirect call case. The worker is reached through a function pointer, the
# dispatch parks the caller on the worker frame, and the fork inside that frame
# is performed by the kernel. Both branches run, so the parent branch reads the
# pipe and reaps the child with its code. A dispatch that only started the
# callee without parking the caller would run the child branch and leave the
# parent branch waiting, which is the r22 failure this case pins down.
indirect_run=$(awk '/accept indirect run/ {print $4}' <<<"$output")
indirect_worker=$(awk '/accept indirect run/ {print $6}' <<<"$output")
indirect_child=$(awk '/accept indirect run/ {print $8}' <<<"$output")
indirect_code=$(awk '/accept indirect run/ {print $10}' <<<"$output")
indirect_parent=$(awk '/accept indirect run/ {print $12}' <<<"$output")
indirect_bytes=$(awk '/accept indirect run/ {print $14}' <<<"$output")
indirect_wanted=$(awk '/accept indirect run/ {print $16}' <<<"$output")
indirect_text=$(awk '/accept indirect text / {sub(/^accept indirect text /, ""); print}' <<<"$output")
if [ "$indirect_run" != "0" ] || [ "$indirect_worker" != "0" ] ||
   [ "$indirect_child" != "2" ] || [ "$indirect_code" != "62" ]; then
  echo "FAIL the indirect case reported run $indirect_run worker $indirect_worker child $indirect_child code $indirect_code"
  exit 1
fi
if [ "$indirect_parent" != "1" ] || [ "$indirect_bytes" != "$indirect_wanted" ] ||
   [ "$indirect_text" != "EMX11 indirect fork" ]; then
  echo "FAIL the indirect case reported parent $indirect_parent bytes $indirect_bytes of $indirect_wanted text $indirect_text"
  exit 1
fi
echo "PASS the indirect callee forked, its parent branch ran and read $indirect_bytes bytes"
echo "PASS the indirect parent reaped child $indirect_child with code $indirect_code"

# The noreturn frame called through its driver directly, with no kernel turn in
# between. The exit suspend writes the code into the frame result cell and marks
# the frame ended, so the caller stops at the call and hands the same code up,
# two end markers and the host main deep. The lines after the two calls must not
# appear, the line before the first call must, and the exit status has to be the
# code the deepest frame asked for, because the module return value is where the
# unwound chain leaves it.
set +e
noreturn_output=$("$NODE" run.mjs noreturn 2>&1)
noreturn_status=$?
set -e
case "$noreturn_output" in
  *"accept noreturn direct begin"*) : ;;
  *) echo "FAIL the noreturn case never reached its call, $noreturn_output"; exit 1 ;;
esac
case "$noreturn_output" in
  *"accept noreturn direct continued"*)
    echo "FAIL the caller ran on after the child ended, $noreturn_output"
    exit 1 ;;
esac
case "$noreturn_output" in
  *"accept noreturn direct middle continued"*)
    echo "FAIL the middle caller ran on after the child ended, $noreturn_output"
    exit 1 ;;
esac
if [ "$noreturn_status" != "$DEAD_END_CODE" ]; then
  echo "FAIL the unwound chain ended with status $noreturn_status instead of $DEAD_END_CODE, $noreturn_output"
  exit 1
fi
echo "PASS the unwound chain kept the exit code, status $noreturn_status, and ran no line after either call"

# The same probe through a function pointer, built with the strict pipeline. The
# candidate table names the callee, the site dispatches to its coroutine and the
# caller parks, so strict mode builds the module instead of stopping it. The
# probe exits, the caller stops at the call, and the code travels up the caller
# chain to the module return value, the same shape the direct call has.
emcc -emit-llvm -c "$REPO_ROOT/temp/fork-accept/host_indirect.c" -o host_indirect.bc
"$LLVM_LINK" accept.bc host_indirect.bc kernel.bc -o indirect.bc
"$OPT" --load-pass-plugin="$PLUGIN" --passes=forkable-coroutinize indirect.bc \
  -o indirect_strict.bc 2>&1 | tee indirect_strict.log
if grep -q "bounded " indirect_strict.log; then
  echo "FAIL strict mode left an indirect site bounded, $(grep 'bounded ' indirect_strict.log | head -1)"
  exit 1
fi
"$LLVM_DIS" indirect_strict.bc -o indirect_strict.ll
grep -q "define ptr @main.coro" indirect_strict.ll \
  || { echo "FAIL the indirect caller was not turned into a coroutine"; exit 1; }
main_body=$(awk "/^define ptr @main[.]coro[(]/,/^}/" indirect_strict.ll)
case "$main_body" in
  *"@em_x11_fork_accept_noreturn_direct.coro"*) : ;;
  *) echo "FAIL the indirect site did not call the candidate coroutine"; exit 1 ;;
esac
echo "PASS strict mode built the indirect site as a dispatch over its candidate"

emcc indirect_strict.bc -o indirect.mjs --js-library "$REPO_ROOT/temp/fork-accept/sleep_library.js"
cat > run_indirect.mjs <<'EOF'
import factory from './indirect.mjs';
await factory({});
EOF
set +e
indirect_output=$("$NODE" run_indirect.mjs 2>&1)
indirect_status=$?
set -e
case "$indirect_output" in
  *"accept noreturn direct begin"*) : ;;
  *) echo "FAIL the indirect case never reached its call, $indirect_output"; exit 1 ;;
esac
case "$indirect_output" in
  *"accept noreturn indirect run"*)
    echo "FAIL the indirect caller ran on after the callee ended, $indirect_output"
    exit 1 ;;
esac
case "$indirect_output" in
  *"accept noreturn indirect returned"*)
    echo "FAIL the indirect caller ran on after the callee ended, $indirect_output"
    exit 1 ;;
esac
if [ "$indirect_status" != "$DEAD_END_CODE" ]; then
  echo "FAIL the indirect chain ended with status $indirect_status instead of $DEAD_END_CODE, $indirect_output"
  exit 1
fi
echo "PASS the strict dispatch parked the caller on the callee and kept status $indirect_status"
