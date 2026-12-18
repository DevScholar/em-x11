// The fork acceptance demo, one fork, one pipe, one wait.
//
// The parent creates a pipe and forks. The child closes the read end, writes a
// known payload, closes the write end and calls exit with a code the parent
// checks. The parent drains the pipe, waits for the child and prints the status
// and the bytes it read. This is the smallest program that calls fork, pipe,
// waitpid and exit for real, so it is the entry the team acceptance uses.
//
// The same file also runs the four smaller cases this round adds. One exits
// from the root program, which still ends the whole instance with the code it
// asked for, and one exits from a helper two frames deep in a child, which only
// ends that child. One child leaves through `exit` with a stdio buffer still
// full, one through `_exit` with the same buffer, and one child exit is
// reported to a parent that installed a SIGCHLD handler. The next case is a
// helper that returns nothing, which is a frame now, so its `exit` ends only the
// child that calls it. This round adds a case whose helpers return i64, double
// and pointer values, with a void writer beside them. A later case blocks
// SIGCHLD around two child exits and reads the
// pending bit back with sigpending. The sigwait case blocks SIGCHLD with no
// handler installed, which is the case older rounds did not record, and takes
// two child exits with sigwait and sigwaitinfo. This round adds the timed form.
// One child suspends first and then sends SIGUSR1, so the parent really parks in
// sigtimedwait with no timeout, and the two calls that follow measure the zero
// timeout and a ten millisecond timeout with no signal to take. This round adds
// a stopped and continued child, taken with WUNTRACED and WCONTINUED, and two
// waitid calls that fill a siginfo_t, the second with WNOWAIT so the child stays
// reaped by the waitpid that follows.
//
// This round adds two roots whose return type is wider than a status byte. One
// returns an i64 and one a double, both with a high half that is not zero, so
// the whole word the kernel reads back is the evidence that the full value
// crossed the frame. The last case calls a noreturn frame through its driver
// directly, with no kernel turn in between, which is the call that used to
// resume the frame a second time after it had already ended. That caller now
// stops at the call as well, so the line it prints after the call is the one
// that must not appear and the run result is the cell it never wrote.

#include <errno.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern int forkable_kernel_root_atexit_count(void);
extern void forkable_suspend(void);
extern void *accept_main_coro(int initial) __asm__("accept_main.coro");
extern void *accept_root_main_coro(int initial) __asm__("accept_root_main.coro");
extern void *accept_nested_main_coro(int initial)
    __asm__("accept_nested_main.coro");
extern void *accept_flush_main_coro(int initial) __asm__("accept_flush_main.coro");
extern void *accept_sigchld_main_coro(int initial)
    __asm__("accept_sigchld_main.coro");
extern void *accept_sigchld_pending_main_coro(int initial)
    __asm__("accept_sigchld_pending_main.coro");
extern void *accept_sigwait_main_coro(int initial)
    __asm__("accept_sigwait_main.coro");
extern void *accept_sigtimedwait_main_coro(int initial)
    __asm__("accept_sigtimedwait_main.coro");
extern void *accept_waitid_main_coro(int initial)
    __asm__("accept_waitid_main.coro");
extern void *accept_siginfo_main_coro(int initial)
    __asm__("accept_siginfo_main.coro");
extern void *accept_group_main_coro(int initial)
    __asm__("accept_group_main.coro");
extern void *accept_atexit_main_coro(int initial)
    __asm__("accept_atexit_main.coro");
extern void *accept_void_main_coro(int initial)
    __asm__("accept_void_main.coro");
extern void *accept_typed_main_coro(int initial)
    __asm__("accept_typed_main.coro");
extern void *accept_kill_main_coro(int initial)
    __asm__("accept_kill_main.coro");
extern void *accept_sleep_main_coro(int initial)
    __asm__("accept_sleep_main.coro");
extern void *accept_wide_main_coro(int initial)
    __asm__("accept_wide_main.coro");
extern void *accept_double_main_coro(int initial)
    __asm__("accept_double_main.coro");
extern void *accept_indirect_main_coro(int initial)
    __asm__("accept_indirect_main.coro");
extern long long forkable_kernel_root_result_word(void);

// The two counters the kernel keeps for the deadline loop, so the sleep case can
// report how many passes it made and what it asked the host to sleep.
extern int forkable_debug_wait_passes;
extern int forkable_debug_sleep_calls;
extern long long forkable_debug_sleep_milliseconds;

#define CHILD_EXIT_CODE 42
#define ROOT_EXIT_CODE 7
#define NESTED_EXIT_CODE 43
#define FLUSH_EXIT_CODE 44
#define DROP_EXIT_CODE 45
#define ATEXIT_EXIT_CODE 46
#define ATEXIT_AGAIN_CODE 47
#define ATEXIT_DROP_CODE 48
#define VOID_EXIT_CODE 9
#define SIGCHLD_CHILD_CODE 51
#define SIGCHLD_PENDING_FIRST_CODE 52
#define SIGCHLD_PENDING_SECOND_CODE 53
#define SIGWAIT_FIRST_CODE 54
#define SIGWAIT_SECOND_CODE 55
#define SIGTIMEDWAIT_CHILD_CODE 56
#define SIGTIMEDWAIT_SHORT_MILLISECONDS 10
#define WAITID_STOPPED_CHILD_CODE 57
#define WAITID_EXIT_CHILD_CODE 58
#define WAITID_KEEP_CHILD_CODE 59
#define SIGINFO_CHILD_CODE 61
#define GROUP_CHILD_CODE 63
#define KILL_TAKEN_CHILD_CODE 64
#define KILL_UNTAKEN_CHILD_CODE 65
#define KILL_REPORTED_CHILD_CODE 66
#define SLEEP_WAIT_MILLISECONDS 25
// A root return wider than the status byte. The high half is not zero, so the
// whole word readback is what shows the value crossed the frame intact, and the
// low byte is the status the run checks.
#define WIDE_ROOT_WORD 0x0000000100000042LL
#define WIDE_DOUBLE_WORD 0x0000000100000043ULL
// The code the directly called noreturn frame asks for. No kernel turn runs
// it, so the request only records the code and the probe reads that it
// returned.
#define DEAD_END_CODE 70
#define SIGFRAME_MAGIC 0x53494746u
// The indirect call case. The child writes a short payload and leaves with its
// own code, and the parent branch of the same worker frame has to read the
// payload and reap it, which is what a dispatch that only runs the child branch
// cannot do.
#define INDIRECT_CHILD_CODE 62

// sigreturn has no declaration in the C library, because a real program reaches
// it through the trampoline the kernel installs. Here the kernel gives it a body
// and the pass turns this call into a kernel call, so the declaration is enough.
extern int sigreturn(void *context);
#define SIGCHLD_NUMBER 17
#define ATEXIT_FIRST_TAG 61
#define ATEXIT_SECOND_TAG 62
#define ATEXIT_DROP_TAG 63
#define ACCEPT_BUFFER_SIZE 64
#define ACCEPT_FILE_SIZE 64

static const char payload[] = "EMX11 fork acceptance\n";
static const char indirect_payload[] = "EMX11 indirect fork\n";
static const char flush_path[] = "/accept-flush.txt";
static const char drop_path[] = "/accept-drop.txt";
static const char flush_text[] = "accept flushed bytes";

static char read_buffer[ACCEPT_BUFFER_SIZE];
static char flush_file_text[ACCEPT_FILE_SIZE];
static char drop_file_text[ACCEPT_FILE_SIZE];
static int accept_payload_size;
static int accept_read_bytes;
static int accept_child_pid;
static int accept_reaped_pid;
static int accept_child_status;
static int accept_nested_child_code;
static int accept_nested_reaped_pid;
static int accept_void_reaped_pid;
static int accept_void_child_code;
static int accept_typed_bytes;
static int accept_typed_wide_ok;
static int accept_typed_half_ok;
static int accept_typed_text_ok;
static int accept_flush_file_bytes;
static int accept_flush_reaped_pid;
static int accept_flush_child_code;
static int accept_drop_file_bytes;
static int accept_drop_reaped_pid;
static int accept_drop_child_code;
static int accept_sigchld_hits;
static int accept_sigchld_number;
static int accept_sigchld_reaped_pid;
static int accept_sigchld_child_code;
static int accept_sigchld_pending_install;
static int accept_sigchld_pending_block;
static int accept_sigchld_pending_masked;
static int accept_sigchld_pending_first_reaped_pid;
static int accept_sigchld_pending_first_child_code;
static int accept_sigchld_pending_second_reaped_pid;
static int accept_sigchld_pending_second_child_code;
static int accept_sigchld_pending_result;
static int accept_sigchld_pending_member;
static int accept_sigchld_pending_hits;
static int accept_sigchld_pending_hits_before;
static int accept_sigchld_pending_hits_after;
static int accept_sigchld_pending_number;
static int accept_sigchld_pending_unblock;
static int accept_sigwait_block;
static int accept_sigwait_masked;
static int accept_sigwait_before;
static int accept_sigwait_result;
static int accept_sigwait_number;
static int accept_sigwait_after;
static int accept_sigwait_first_reaped_pid;
static int accept_sigwait_first_child_code;
static int accept_sigwait_info_result;
static int accept_sigwait_info_signo;
static int accept_sigwait_info_pid;
static int accept_sigwait_info_code;
static int accept_sigwait_info_status;
static int accept_sigwait_second_reaped_pid;
static int accept_sigwait_second_child_code;
static int accept_sigwait_unblock;
static int accept_sigtimedwait_block;
static int accept_sigtimedwait_masked;
static int accept_sigtimedwait_result;
static int accept_sigtimedwait_signo;
static int accept_sigtimedwait_source;
static int accept_sigtimedwait_code;
static int accept_sigtimedwait_status;
static int accept_sigtimedwait_reaped_pid;
static int accept_sigtimedwait_reaped_code;
static int accept_sigtimedwait_zero_result;
static int accept_sigtimedwait_zero_errno;
static int accept_sigtimedwait_short_result;
static int accept_sigtimedwait_short_errno;
static int accept_sigtimedwait_short_elapsed;
static int accept_sigtimedwait_unblock;
static int accept_waitid_stop_pid;
static int accept_waitid_stop_status;
static int accept_waitid_stop_stopped;
static int accept_waitid_stop_signal;
static int accept_waitid_continue_result;
static int accept_waitid_continue_pid;
static int accept_waitid_continue_errno;
static int accept_waitid_continue_status;
static int accept_waitid_final_pid;
static int accept_waitid_final_code;
static int accept_waitid_info_result;
static int accept_waitid_info_signo;
static int accept_waitid_info_pid;
static int accept_waitid_info_code;
static int accept_waitid_info_status;
static int accept_waitid_reaped_pid;
static int accept_waitid_reaped_errno;
static int accept_waitid_nowait_result;
static int accept_waitid_nowait_pid;
static int accept_waitid_nowait_code;
static int accept_waitid_nowait_status;
static int accept_waitid_nowait_reaped_pid;
static int accept_siginfo_install;
static int accept_siginfo_calls;
static int accept_siginfo_signo;
static int accept_siginfo_source;
static int accept_siginfo_code;
static int accept_siginfo_status;
static int accept_siginfo_frame_magic;
static int accept_siginfo_frame_flags;
static int accept_siginfo_context_null;
static int accept_siginfo_sigreturn;
static int accept_siginfo_chld_blocked;
static int accept_siginfo_usr1_blocked;
static int accept_siginfo_bad_result;
static int accept_siginfo_bad_errno;
static int accept_siginfo_reaped;
static int accept_siginfo_reaped_code;
static int accept_group_pgrp;
static int accept_group_sid;
static int accept_group_getpgid_self;
static int accept_group_root_setsid;
static int accept_group_root_errno;
static int accept_group_record;
static int accept_group_session_pid;
static int accept_group_session_pgrp;
static int accept_group_session_sid;
static int accept_group_session_reaped;
static int accept_group_child;
static int accept_group_setpgid;
static int accept_group_getpgid;
static int accept_group_kill;
static int accept_group_info_result;
static int accept_group_info_pid;
static int accept_group_info_code;
static int accept_group_info_status;
static int accept_group_reaped;
static int accept_group_reaperrno;
static int accept_atexit_tag;
static int accept_atexit_first_reaped_pid;
static int accept_atexit_first_child_code;
static int accept_atexit_again_reaped_pid;
static int accept_atexit_again_child_code;
static int accept_atexit_drop_reaped_pid;
static int accept_atexit_drop_child_code;
static int accept_atexit_count_after_first;
static int accept_atexit_count_after_again;
static int accept_atexit_count_after_drop;
static int accept_kill_stop_pid;
static int accept_kill_stop_stopped;
static int accept_kill_stop_signal;
static int accept_kill_result;
static int accept_kill_pid;
static int accept_kill_signaled;
static int accept_kill_term;
static int accept_kill_stopped_again;
static int accept_kill_untaken_result;
static int accept_kill_untaken_pid;
static int accept_kill_untaken_signaled;
static int accept_kill_untaken_term;
static int accept_kill_untaken_stopped;
static int accept_kill_info_result;
static int accept_kill_info_code;
static int accept_kill_info_status;
static int accept_kill_gone_result;
static int accept_kill_gone_errno;
static int accept_kill_install_result;
static int accept_kill_install_errno;
static int accept_kill_blocked;
static int accept_kill_stop_blocked;
static int accept_sleep_result;
static int accept_sleep_errno;
static int accept_sleep_elapsed;
static int accept_sleep_passes;
static int accept_sleep_calls;
static int accept_sleep_total;
static char accept_indirect_buffer[ACCEPT_BUFFER_SIZE];
static int accept_indirect_payload_size;
static int accept_indirect_read_bytes;
static int accept_indirect_child_pid;
static int accept_indirect_reaped_pid;
static int accept_indirect_child_code;
static int accept_indirect_parent_ran;
static int accept_indirect_worker_result;

// A stdio stream on a name in the module file system is the only place a
// buffered write can be read back after the writer is gone, because the bytes
// leave the process image only when the stream is flushed.
static int accept_read_file(const char *path, char *buffer, int capacity) {
  FILE *stream = fopen(path, "r");
  if (stream == 0) {
    return -1;
  }
  int total = (int)fread(buffer, 1, (size_t)(capacity - 1), stream);
  buffer[total] = 0;
  fclose(stream);
  return total;
}

int accept_main(int initial) {
  int fds[2];
  if (pipe(fds) != 0) {
    return 1;
  }
  int pid = fork();
  if (pid == 0) {
    close(fds[0]);
    int written = 0;
    int size = (int)(sizeof(payload) - 1);
    while (written < size) {
      int chunk = write(fds[1], payload + written, size - written);
      if (chunk <= 0) {
        break;
      }
      written += chunk;
    }
    close(fds[1]);
    exit(CHILD_EXIT_CODE);
  }
  if (pid < 0) {
    return 2;
  }
  accept_child_pid = pid;
  close(fds[1]);
  int total = 0;
  int chunk = 0;
  while ((chunk = read(fds[0], read_buffer + total,
                       ACCEPT_BUFFER_SIZE - total)) > 0) {
    total += chunk;
  }
  close(fds[0]);
  accept_read_bytes = total;
  int status = 0;
  accept_reaped_pid = waitpid(pid, &status, 0);
  accept_child_status = status;
  return 0;
}

// A program that exits from its own root still ends the whole instance, so the
// run result is the code it asked for. `_exit` is the other entry point the
// pass lowers. The guard block keeps a return in the function, because the
// statement after a non returning call is removed.
int accept_root_main(int initial) {
  if (initial < 0) {
    return 1;
  }
  _exit(ROOT_EXIT_CODE);
}

// The helper is a frame above the caller, so an exit here ends the process from
// a depth of two. The caller is never resumed.
int accept_finish(int code) {
  if (code < 0) {
    return 1;
  }
  _exit(code);
}

int accept_nested_main(int initial) {
  int pid = fork();
  if (pid == 0) {
    accept_finish(NESTED_EXIT_CODE);
    return 1;
  }
  if (pid < 0) {
    return 2;
  }
  int status = 0;
  accept_nested_reaped_pid = waitpid(pid, &status, 0);
  accept_nested_child_code = (status >> 8) & 0xff;
  return 0;
}

// `exit` flushes the stdio streams and `_exit` does not. Both children write a
// short line into a named file through a buffered stream and leave immediately.
// The parent waits for each child and reads the name back, so the byte count is
// the flush itself and nothing else.
int accept_flush_main(int initial) {
  int pid = fork();
  if (pid == 0) {
    FILE *stream = fopen(flush_path, "w");
    if (stream != 0) {
      fprintf(stream, "%s", flush_text);
    }
    exit(FLUSH_EXIT_CODE);
  }
  if (pid < 0) {
    return 2;
  }
  int status = 0;
  accept_flush_reaped_pid = waitpid(pid, &status, 0);
  accept_flush_child_code = (status >> 8) & 0xff;
  accept_flush_file_bytes =
      accept_read_file(flush_path, flush_file_text, ACCEPT_FILE_SIZE);

  int drop_pid = fork();
  if (drop_pid == 0) {
    FILE *stream = fopen(drop_path, "w");
    if (stream != 0) {
      fprintf(stream, "%s", flush_text);
    }
    _exit(DROP_EXIT_CODE);
  }
  if (drop_pid < 0) {
    return 3;
  }
  int drop_status = 0;
  accept_drop_reaped_pid = waitpid(drop_pid, &drop_status, 0);
  accept_drop_child_code = (drop_status >> 8) & 0xff;
  accept_drop_file_bytes =
      accept_read_file(drop_path, drop_file_text, ACCEPT_FILE_SIZE);
  return 0;
}

// The handler only counts, because the kernel calls it as a plain function at a
// turn boundary and a handler that suspended would have no frame to park.
static void accept_sigchld_handler(int number) {
  accept_sigchld_hits++;
  accept_sigchld_number = number;
}

// The parent installs a SIGCHLD handler with SA_RESTART and blocks in waitpid.
// The child exit reaps first and then raises the signal, so the handler runs
// before the wait returns and the wait keeps its result.
int accept_sigchld_main(int initial) {
  struct sigaction action;
  memset(&action, 0, sizeof action);
  action.sa_handler = accept_sigchld_handler;
  action.sa_flags = SA_RESTART;
  sigemptyset(&action.sa_mask);
  if (sigaction(SIGCHLD, &action, 0) != 0) {
    return 1;
  }
  int pid = fork();
  if (pid == 0) {
    exit(SIGCHLD_CHILD_CODE);
  }
  if (pid < 0) {
    return 2;
  }
  int status = 0;
  accept_sigchld_reaped_pid = waitpid(pid, &status, 0);
  accept_sigchld_child_code = (status >> 8) & 0xff;
  return 0;
}

// The pending case needs the same counting handler, because a handler that
// suspended would have no frame to park in a kernel turn.
static void accept_sigchld_pending_handler(int number) {
  accept_sigchld_pending_hits++;
  accept_sigchld_pending_number = number;
}

// The parent installs a handler, blocks SIGCHLD, then forks two children that
// leave through `exit` one at a time. The blocked signal is recorded in the
// pending mask and the parent reads it back with sigpending after both waits,
// so the wait results and the pending bit are both visible. Two exits produce
// one bit, because a standard signal is not queued. The mask from before the
// block is restored at the end, the handler runs on the next turn of this
// process, and a suspend in between is what gives the kernel that turn.
int accept_sigchld_pending_main(int initial) {
  struct sigaction action;
  memset(&action, 0, sizeof action);
  action.sa_handler = accept_sigchld_pending_handler;
  action.sa_flags = 0;
  sigemptyset(&action.sa_mask);
  accept_sigchld_pending_install = sigaction(SIGCHLD, &action, 0) == 0;

  sigset_t blocked;
  sigset_t saved;
  sigemptyset(&blocked);
  sigaddset(&blocked, SIGCHLD);
  accept_sigchld_pending_block =
      sigprocmask(SIG_BLOCK, &blocked, &saved) == 0;

  sigset_t read_back;
  sigemptyset(&read_back);
  sigprocmask(0, 0, &read_back);
  accept_sigchld_pending_masked = sigismember(&read_back, SIGCHLD);

  int first_pid = fork();
  if (first_pid == 0) {
    exit(SIGCHLD_PENDING_FIRST_CODE);
  }
  if (first_pid < 0) {
    return 1;
  }
  int first_status = 0;
  accept_sigchld_pending_first_reaped_pid =
      waitpid(first_pid, &first_status, 0);
  accept_sigchld_pending_first_child_code = (first_status >> 8) & 0xff;

  int second_pid = fork();
  if (second_pid == 0) {
    exit(SIGCHLD_PENDING_SECOND_CODE);
  }
  if (second_pid < 0) {
    return 2;
  }
  int second_status = 0;
  accept_sigchld_pending_second_reaped_pid =
      waitpid(second_pid, &second_status, 0);
  accept_sigchld_pending_second_child_code = (second_status >> 8) & 0xff;

  sigset_t pending;
  sigemptyset(&pending);
  accept_sigchld_pending_result = sigpending(&pending);
  accept_sigchld_pending_member = sigismember(&pending, SIGCHLD);
  accept_sigchld_pending_hits_before = accept_sigchld_pending_hits;

  accept_sigchld_pending_unblock = sigprocmask(SIG_SETMASK, &saved, 0) == 0;
  forkable_suspend();
  accept_sigchld_pending_hits_after = accept_sigchld_pending_hits;
  return 0;
}

// The parent installs no SIGCHLD handler, blocks the signal and leaves each
// child unreaped until the take returns. A blocked SIGCHLD with the default
// action stays pending, which is the case the pending probe could not show
// because it installed a handler. sigwait reports zero, stores the number and
// clears the bit, and the wait still reaps the child. The second child covers
// sigwaitinfo, whose siginfo_t carries the pid, the code and the status of the
// child that ended.
int accept_sigwait_main(int initial) {
  sigset_t watched;
  sigset_t saved;
  sigemptyset(&watched);
  sigaddset(&watched, SIGCHLD);
  accept_sigwait_block = sigprocmask(SIG_BLOCK, &watched, &saved) == 0;

  sigset_t read_back;
  sigemptyset(&read_back);
  sigprocmask(0, 0, &read_back);
  accept_sigwait_masked = sigismember(&read_back, SIGCHLD);

  // The mask is read before the fork, so the zero is the state of the parent
  // and not a race with the child that is about to run.
  sigset_t pending;
  sigemptyset(&pending);
  sigpending(&pending);
  accept_sigwait_before = sigismember(&pending, SIGCHLD);

  int first_pid = fork();
  if (first_pid == 0) {
    exit(SIGWAIT_FIRST_CODE);
  }
  if (first_pid < 0) {
    return 1;
  }
  int number = 0;
  accept_sigwait_result = sigwait(&watched, &number);
  accept_sigwait_number = number;

  sigemptyset(&pending);
  sigpending(&pending);
  accept_sigwait_after = sigismember(&pending, SIGCHLD);

  int first_status = 0;
  accept_sigwait_first_reaped_pid = waitpid(first_pid, &first_status, 0);
  accept_sigwait_first_child_code = (first_status >> 8) & 0xff;

  int second_pid = fork();
  if (second_pid == 0) {
    exit(SIGWAIT_SECOND_CODE);
  }
  if (second_pid < 0) {
    return 2;
  }
  siginfo_t detail;
  memset(&detail, 0, sizeof detail);
  accept_sigwait_info_result = sigwaitinfo(&watched, &detail);
  accept_sigwait_info_signo = detail.si_signo;
  accept_sigwait_info_pid = (int)detail.si_pid;
  accept_sigwait_info_code = detail.si_code;
  accept_sigwait_info_status = detail.si_status;

  int second_status = 0;
  accept_sigwait_second_reaped_pid = waitpid(second_pid, &second_status, 0);
  accept_sigwait_second_child_code = (second_status >> 8) & 0xff;
  accept_sigwait_unblock = sigprocmask(SIG_SETMASK, &saved, 0) == 0;
  return 0;
}

// The parent blocks SIGUSR1 and SIGCHLD, and the child suspends once before it
// sends the user signal, so the parent reaches the call with nothing pending and
// really waits. The null timeout form must then return with the number and the
// siginfo of that one delivery. The zero timeout form finds nothing and reports
// EAGAIN once, and the ten millisecond form reports the same failure after the
// deadline the kernel measured with the clock poll and select use.
int accept_sigtimedwait_main(int initial) {
  sigset_t watched;
  sigset_t saved;
  sigemptyset(&watched);
  sigaddset(&watched, SIGUSR1);
  sigaddset(&watched, SIGCHLD);
  accept_sigtimedwait_block = sigprocmask(SIG_BLOCK, &watched, &saved) == 0;

  sigset_t read_back;
  sigemptyset(&read_back);
  sigprocmask(0, 0, &read_back);
  accept_sigtimedwait_masked =
      sigismember(&read_back, SIGUSR1) == 1 &&
      sigismember(&read_back, SIGCHLD) == 1;

  int pid = fork();
  if (pid == 0) {
    forkable_suspend();
    kill(1, SIGUSR1);
    exit(SIGTIMEDWAIT_CHILD_CODE);
  }
  if (pid < 0) {
    return 1;
  }

  sigset_t user_set;
  sigemptyset(&user_set);
  sigaddset(&user_set, SIGUSR1);
  siginfo_t detail;
  memset(&detail, 0, sizeof detail);
  accept_sigtimedwait_result = sigtimedwait(&user_set, &detail, 0);
  accept_sigtimedwait_signo = detail.si_signo;
  accept_sigtimedwait_source = (int)detail.si_pid;
  accept_sigtimedwait_code = detail.si_code;
  accept_sigtimedwait_status = detail.si_status;

  int status = 0;
  accept_sigtimedwait_reaped_pid = waitpid(pid, &status, 0);
  accept_sigtimedwait_reaped_code = (status >> 8) & 0xff;

  // Nothing is pending for this set, so the zero form checks once and fails.
  struct timespec no_wait;
  no_wait.tv_sec = 0;
  no_wait.tv_nsec = 0;
  errno = 0;
  accept_sigtimedwait_zero_result = sigtimedwait(&user_set, 0, &no_wait);
  accept_sigtimedwait_zero_errno = errno;

  // The same empty set with a real limit has to wait for the clock and then
  // report the same failure. The elapsed reading comes from the caller, so a
  // call that returned at once would show up as a small number.
  struct timespec short_wait;
  short_wait.tv_sec = 0;
  short_wait.tv_nsec = SIGTIMEDWAIT_SHORT_MILLISECONDS * 1000000;
  struct timespec started;
  struct timespec finished;
  clock_gettime(CLOCK_MONOTONIC, &started);
  errno = 0;
  accept_sigtimedwait_short_result = sigtimedwait(&user_set, 0, &short_wait);
  accept_sigtimedwait_short_errno = errno;
  clock_gettime(CLOCK_MONOTONIC, &finished);
  accept_sigtimedwait_short_elapsed =
      (int)((finished.tv_sec - started.tv_sec) * 1000 +
            (finished.tv_nsec - started.tv_nsec) / 1000000);

  accept_sigtimedwait_unblock = sigprocmask(SIG_SETMASK, &saved, 0) == 0;
  return 0;
}

// A child that raises SIGSTOP leaves the run queue and keeps its frame. The
// parent takes the stop with waitpid and WUNTRACED, sends SIGCONT, takes the
// resume with WCONTINUED, and then reaps the child with the code it chose after
// the resume. A second child is reported by waitid, which fills the siginfo_t
// with the pid, CLD_EXITED and the code, and reaps the child, so the waitpid
// behind it finds nothing and reports ECHILD. A third child is reported by a
// waitid with WNOWAIT, which leaves it for the waitpid that follows.
int accept_waitid_main(int initial) {
  // One module instance runs several of these programs, and the entry process
  // keeps the handler table its previous run left behind. This case asks for the
  // default action, so no borrowed handler can interrupt its waits.
  signal(SIGCHLD, SIG_DFL);
  int pid = fork();
  if (pid == 0) {
    raise(SIGSTOP);
    forkable_suspend();
    exit(WAITID_STOPPED_CHILD_CODE);
  }
  if (pid < 0) {
    return 1;
  }
  int status = 0;
  accept_waitid_stop_pid = waitpid(pid, &status, WUNTRACED);
  accept_waitid_stop_status = status;
  accept_waitid_stop_stopped = WIFSTOPPED(status);
  accept_waitid_stop_signal = WSTOPSIG(status);

  accept_waitid_continue_result = kill(pid, SIGCONT);
  status = 0;
  errno = 0;
  accept_waitid_continue_pid = waitpid(pid, &status, WCONTINUED);
  accept_waitid_continue_errno = errno;
  accept_waitid_continue_status = status;
  status = 0;
  accept_waitid_final_pid = waitpid(pid, &status, 0);
  accept_waitid_final_code = (status >> 8) & 0xff;

  int exit_pid = fork();
  if (exit_pid == 0) {
    exit(WAITID_EXIT_CHILD_CODE);
  }
  if (exit_pid < 0) {
    return 2;
  }
  siginfo_t detail;
  memset(&detail, 0, sizeof detail);
  accept_waitid_info_result = waitid(P_PID, exit_pid, &detail, WEXITED);
  accept_waitid_info_signo = detail.si_signo;
  accept_waitid_info_pid = (int)detail.si_pid;
  accept_waitid_info_code = detail.si_code;
  accept_waitid_info_status = detail.si_status;
  errno = 0;
  accept_waitid_reaped_pid = waitpid(exit_pid, &status, WNOHANG);
  accept_waitid_reaped_errno = errno;

  int keep_pid = fork();
  if (keep_pid == 0) {
    exit(WAITID_KEEP_CHILD_CODE);
  }
  if (keep_pid < 0) {
    return 3;
  }
  memset(&detail, 0, sizeof detail);
  accept_waitid_nowait_result =
      waitid(P_PID, keep_pid, &detail, WEXITED | WNOWAIT);
  accept_waitid_nowait_pid = (int)detail.si_pid;
  accept_waitid_nowait_code = detail.si_code;
  accept_waitid_nowait_status = detail.si_status;
  status = 0;
  accept_waitid_nowait_reaped_pid = waitpid(keep_pid, &status, 0);
  return 0;
}

// A three argument handler reads the delivery from the structure and the frame
// the kernel built for it. The frame starts with its magic and the flags word,
// and sigreturn asks the kernel to keep the mask the handler ran under, which is
// how the case tells the restore path apart from a plain return. A pointer the
// kernel did not build is refused, so a handler cannot make it read an object it
// does not own.
static void accept_siginfo_handler(int number, siginfo_t *info, void *context) {
  accept_siginfo_calls++;
  accept_siginfo_signo = info != 0 ? info->si_signo : 0;
  accept_siginfo_source = info != 0 ? (int)info->si_pid : 0;
  accept_siginfo_code = info != 0 ? info->si_code : 0;
  accept_siginfo_status = info != 0 ? info->si_status : 0;
  accept_siginfo_context_null = context == 0;
  accept_siginfo_frame_magic =
      context != 0 ? (int)(*(unsigned int *)context) : 0;
  accept_siginfo_frame_flags =
      context != 0 ? (int)(*((unsigned int *)context + 1)) : 0;
  accept_siginfo_sigreturn = context != 0 ? sigreturn(context) : -1;
}

int accept_siginfo_main(int initial) {
  struct sigaction action;
  memset(&action, 0, sizeof action);
  action.sa_sigaction = accept_siginfo_handler;
  action.sa_flags = SA_SIGINFO | SA_RESTART;
  sigemptyset(&action.sa_mask);
  accept_siginfo_install = sigaction(SIGCHLD, &action, 0) == 0;

  int pid = fork();
  if (pid == 0) {
    exit(SIGINFO_CHILD_CODE);
  }
  if (pid < 0) {
    return 1;
  }
  int status = 0;
  accept_siginfo_reaped = waitpid(pid, &status, 0);
  accept_siginfo_reaped_code = (status >> 8) & 0xff;

  // The handler ran under a mask with SIGCHLD added, and a sigreturn keeps that
  // mask instead of putting the pre delivery one back.
  sigset_t current;
  sigemptyset(&current);
  sigprocmask(0, 0, &current);
  accept_siginfo_chld_blocked = sigismember(&current, SIGCHLD);
  accept_siginfo_usr1_blocked = sigismember(&current, SIGUSR1);

  // A frame the kernel did not build is refused, which is the guard a copied
  // frame needs because the pointer comes from the handler.
  errno = 0;
  accept_siginfo_bad_result = sigreturn(&status);
  accept_siginfo_bad_errno = errno;

  struct sigaction restore;
  memset(&restore, 0, sizeof restore);
  restore.sa_handler = SIG_DFL;
  sigaction(SIGCHLD, &restore, 0);
  return 0;
}

// A process group is what a shell uses to signal a job. The root starts as the
// leader of its own group and session, so setsid fails with EPERM on it. A child
// that only inherited the group is not a leader, starts a session of its own and
// reports the three results through a pipe. A second child is placed in a group
// of its own, and a signal to the negative pid has to reach it through that
// group; the waitid behind it names the group and sees CLD_KILLED.
int accept_group_main(int initial) {
  accept_group_pgrp = getpgrp();
  accept_group_sid = getsid(0);
  accept_group_getpgid_self = getpgid(0);
  errno = 0;
  accept_group_root_setsid = setsid();
  accept_group_root_errno = errno;

  int channel[2];
  if (pipe(channel) != 0) {
    return 1;
  }
  int session_child = fork();
  if (session_child == 0) {
    close(channel[0]);
    int record[3];
    record[0] = setsid();
    record[1] = getpgrp();
    record[2] = getsid(0);
    write(channel[1], record, sizeof record);
    close(channel[1]);
    exit(0);
  }
  if (session_child < 0) {
    return 2;
  }
  close(channel[1]);
  int record[3];
  memset(record, 0, sizeof record);
  accept_group_record = read(channel[0], record, sizeof record);
  close(channel[0]);
  accept_group_session_pid = record[0];
  accept_group_session_pgrp = record[1];
  accept_group_session_sid = record[2];
  int status = 0;
  accept_group_session_reaped = waitpid(session_child, &status, 0);

  int group_child = fork();
  if (group_child == 0) {
    forkable_suspend();
    exit(GROUP_CHILD_CODE);
  }
  if (group_child < 0) {
    return 3;
  }
  accept_group_child = group_child;
  accept_group_setpgid = setpgid(group_child, group_child);
  accept_group_getpgid = getpgid(group_child);
  accept_group_kill = kill(-group_child, SIGTERM);

  siginfo_t detail;
  memset(&detail, 0, sizeof detail);
  accept_group_info_result = waitid(P_PGID, group_child, &detail, WEXITED);
  accept_group_info_pid = (int)detail.si_pid;
  accept_group_info_code = detail.si_code;
  accept_group_info_status = detail.si_status;
  errno = 0;
  accept_group_reaped = waitpid(group_child, &status, 0);
  accept_group_reaperrno = errno;
  return 0;
}

// A stop event the parent already took does not shield a child from SIGKILL. The
// first child stops, the parent takes the stop with WUNTRACED, and the kill then
// has to come back as a signal death from the wait behind it. The second child
// stops with its event still untaken, which is the order the kernel checks
// first, and the kill has to replace that event instead of leaving the parent a
// stopped child it can no longer reach. The third child is the same case through
// waitid, whose siginfo_t has to say CLD_KILLED with the kill number. The last
// part is the refusals: a signal call for a number that cannot be caught reports
// EINVAL, a mask cannot hold it, and a kill for a reaped pid reports ESRCH.
static void accept_kill_handler(int number) { (void)number; }

int accept_kill_main(int initial) {
  signal(SIGCHLD, SIG_DFL);

  int taken = fork();
  if (taken == 0) {
    raise(SIGSTOP);
    forkable_suspend();
    exit(KILL_TAKEN_CHILD_CODE);
  }
  if (taken < 0) {
    return 1;
  }
  int status = 0;
  accept_kill_stop_pid = waitpid(taken, &status, WUNTRACED);
  accept_kill_stop_stopped = WIFSTOPPED(status);
  accept_kill_stop_signal = WSTOPSIG(status);
  accept_kill_result = kill(taken, SIGKILL);
  status = 0;
  accept_kill_pid = waitpid(taken, &status, WUNTRACED);
  accept_kill_signaled = WIFSIGNALED(status);
  accept_kill_term = WTERMSIG(status);
  accept_kill_stopped_again = WIFSTOPPED(status);

  int untaken = fork();
  if (untaken == 0) {
    raise(SIGSTOP);
    forkable_suspend();
    exit(KILL_UNTAKEN_CHILD_CODE);
  }
  if (untaken < 0) {
    return 2;
  }
  siginfo_t detail;
  memset(&detail, 0, sizeof detail);
  // WNOWAIT confirms the stop and keeps the event, so the kill lands on a child
  // that is stopped and still has a stop status waiting for its parent.
  waitid(P_PID, untaken, &detail, WSTOPPED | WNOWAIT);
  accept_kill_untaken_result = kill(untaken, SIGKILL);
  status = 0;
  accept_kill_untaken_pid = waitpid(untaken, &status, WUNTRACED);
  accept_kill_untaken_signaled = WIFSIGNALED(status);
  accept_kill_untaken_term = WTERMSIG(status);
  accept_kill_untaken_stopped = WIFSTOPPED(status);

  int reported = fork();
  if (reported == 0) {
    raise(SIGSTOP);
    forkable_suspend();
    exit(KILL_REPORTED_CHILD_CODE);
  }
  if (reported < 0) {
    return 3;
  }
  memset(&detail, 0, sizeof detail);
  waitid(P_PID, reported, &detail, WSTOPPED | WNOWAIT);
  kill(reported, SIGKILL);
  memset(&detail, 0, sizeof detail);
  accept_kill_info_result = waitid(P_PID, reported, &detail, WEXITED | WSTOPPED);
  accept_kill_info_code = detail.si_code;
  accept_kill_info_status = detail.si_status;
  errno = 0;
  accept_kill_gone_result = kill(reported, SIGKILL);
  accept_kill_gone_errno = errno;

  errno = 0;
  accept_kill_install_result = (int)(long)signal(SIGKILL, accept_kill_handler);
  accept_kill_install_errno = errno;
  sigset_t blocked;
  sigemptyset(&blocked);
  sigaddset(&blocked, SIGKILL);
  sigaddset(&blocked, SIGSTOP);
  sigprocmask(SIG_BLOCK, &blocked, 0);
  sigset_t current;
  sigemptyset(&current);
  sigprocmask(0, 0, &current);
  accept_kill_blocked = sigismember(&current, SIGKILL);
  accept_kill_stop_blocked = sigismember(&current, SIGSTOP);
  return 0;
}

// A timed wait that finds nothing has to wait on the clock. The kernel asks the
// embedder for the remaining time through the sleep hook instead of spinning, so
// one pass covers the deadline. The elapsed reading comes from the caller clock
// and the three numbers come from the kernel, which is what tells a sleep from a
// spin: a spin makes a large pass count and no sleep call.
int accept_sleep_main(int initial) {
  signal(SIGCHLD, SIG_DFL);
  sigset_t watched;
  sigemptyset(&watched);
  sigaddset(&watched, SIGUSR1);
  sigprocmask(SIG_BLOCK, &watched, 0);
  struct timespec limit;
  limit.tv_sec = 0;
  limit.tv_nsec = SLEEP_WAIT_MILLISECONDS * 1000000;
  struct timespec started;
  struct timespec finished;
  clock_gettime(CLOCK_MONOTONIC, &started);
  errno = 0;
  accept_sleep_result = sigtimedwait(&watched, 0, &limit);
  accept_sleep_errno = errno;
  clock_gettime(CLOCK_MONOTONIC, &finished);
  accept_sleep_elapsed =
      (int)((finished.tv_sec - started.tv_sec) * 1000 +
            (finished.tv_nsec - started.tv_nsec) / 1000000);
  accept_sleep_passes = forkable_debug_wait_passes;
  accept_sleep_calls = forkable_debug_sleep_calls;
  accept_sleep_total = (int)forkable_debug_sleep_milliseconds;
  return 0;
}

// The two callbacks only print, in the order the kernel runs them and with the
// tag the process set before it left. The kernel keeps the table in the process
// entry, so the two children that leave through `exit` run this table and the
// one that leaves through `_exit` does not. The third registration goes through
// `__cxa_atexit`, the entry the C++ front end uses, so the argument path is
// covered as well.
extern int __cxa_atexit(void (*function)(void *), void *argument, void *dso);

#define ATEXIT_ARGUMENT 64

static void accept_atexit_first(void) {
  printf("accept atexit handler first tag %d\n", accept_atexit_tag);
}

static void accept_atexit_second(void) {
  printf("accept atexit handler second tag %d\n", accept_atexit_tag);
}

static void accept_atexit_argument(void *argument) {
  printf("accept atexit handler argument %d tag %d\n", (int)(long)argument,
         accept_atexit_tag);
}

// The parent registers both callbacks before the first fork and never runs
// them, because the root ends by returning from the frame. Each child gets a
// copy of the table at the fork. The count the parent reads after every child
// is what shows that a child run of the table leaves the parent registrations
// in place, and the second exit child is what shows they still fire afterwards.
int accept_atexit_main(int initial) {
  if (initial < 0) {
    return 1;
  }
  if (atexit(accept_atexit_first) != 0) {
    return 2;
  }
  if (atexit(accept_atexit_second) != 0) {
    return 3;
  }
  if (__cxa_atexit(accept_atexit_argument, (void *)ATEXIT_ARGUMENT, 0) != 0) {
    return 4;
  }

  int pid = fork();
  if (pid == 0) {
    accept_atexit_tag = ATEXIT_FIRST_TAG;
    exit(ATEXIT_EXIT_CODE);
  }
  if (pid < 0) {
    return 5;
  }
  int status = 0;
  accept_atexit_first_reaped_pid = waitpid(pid, &status, 0);
  accept_atexit_first_child_code = (status >> 8) & 0xff;
  accept_atexit_count_after_first = forkable_kernel_root_atexit_count();

  int again_pid = fork();
  if (again_pid == 0) {
    accept_atexit_tag = ATEXIT_SECOND_TAG;
    exit(ATEXIT_AGAIN_CODE);
  }
  if (again_pid < 0) {
    return 6;
  }
  int again_status = 0;
  accept_atexit_again_reaped_pid = waitpid(again_pid, &again_status, 0);
  accept_atexit_again_child_code = (again_status >> 8) & 0xff;
  accept_atexit_count_after_again = forkable_kernel_root_atexit_count();

  int drop_pid = fork();
  if (drop_pid == 0) {
    accept_atexit_tag = ATEXIT_DROP_TAG;
    _exit(ATEXIT_DROP_CODE);
  }
  if (drop_pid < 0) {
    return 7;
  }
  int drop_status = 0;
  accept_atexit_drop_reaped_pid = waitpid(drop_pid, &drop_status, 0);
  accept_atexit_drop_child_code = (drop_status >> 8) & 0xff;
  accept_atexit_count_after_drop = forkable_kernel_root_atexit_count();
  return 0;
}

// This helper returns nothing. The frame keeps the caller state, and the void
// return has no value to carry, so only the child that calls it ends.
static void accept_void_leave(int code) { exit(code); }

int accept_void_main(int initial) {
  if (initial < 0) {
    return 1;
  }
  forkable_suspend();
  int pid = fork();
  if (pid == 0) {
    accept_void_leave(VOID_EXIT_CODE);
  }
  if (pid < 0) {
    return 2;
  }
  int status = 0;
  accept_void_reaped_pid = waitpid(pid, &status, 0);
  accept_void_child_code = (status >> 8) & 0xff;
  return 0;
}

// Four return types besides i32, each with a libc call that parks the frame.
// The 64 bit value crosses a fork and a wait, the double and the pointer only
// cross a suspend, and the void helper writes to a pipe so its caller continues
// after the resume.
static long long accept_typed_fork_value(int value) {
  int pid = fork();
  if (pid == 0) {
    _exit(0);
  }
  if (pid < 0) {
    return -1;
  }
  int status = 0;
  waitpid(pid, &status, 0);
  return (long long)value * 1000000000LL + 7LL;
}

static double accept_typed_half(double value) {
  forkable_suspend();
  return value / 2.0;
}

static const char *accept_typed_text(const char *text) {
  forkable_suspend();
  return text;
}

static void accept_typed_emit(int descriptor, const char *text, int size) {
  write(descriptor, text, size);
}

int accept_typed_main(int initial) {
  if (initial < 0) {
    return 1;
  }
  int descriptors[2];
  if (pipe(descriptors) != 0) {
    return 2;
  }
  forkable_suspend();
  long long wide = accept_typed_fork_value(3);
  double half = accept_typed_half(9.0);
  const char *text = accept_typed_text("typed");
  accept_typed_emit(descriptors[1], text, 5);
  close(descriptors[1]);
  char buffer[8];
  accept_typed_bytes = read(descriptors[0], buffer, sizeof(buffer));
  close(descriptors[0]);
  accept_typed_wide_ok = (wide == 3000000007LL);
  accept_typed_half_ok = (half == 4.5);
  accept_typed_text_ok = (text[0] == 't' && text[4] == 'd');
  return 0;
}

// A return value wider than the status byte. The root frame packs the whole
// value into one 64 bit cell, the kernel takes the low byte of it as the exit
// status, and the probe reads the whole word back, so a high half that was cut
// on the way out would show up as a different number.
long long accept_wide_main(int initial) {
  if (initial < 0) {
    return 1;
  }
  forkable_suspend();
  return WIDE_ROOT_WORD;
}

// The same path with a double return. The value is built from a bit pattern so
// the low byte of the cell is the byte the run checks and the high half is not
// all zero, which is what a plain small double would give.
static double accept_double_from_bits(unsigned long long bits) {
  double value = 0.0;
  memcpy(&value, &bits, sizeof value);
  return value;
}

double accept_double_main(int initial) {
  if (initial < 0) {
    return 1.0;
  }
  forkable_suspend();
  return accept_double_from_bits(WIDE_DOUBLE_WORD);
}

// A function whose body ends in a non returning call has no return and no done
// store. The pass marks the frame ended at the exit suspend, so the driver that
// this name becomes stops after the first park instead of resuming a coroutine
// that already reached its final suspend. The kernel never sees the request
// here, because no turn runs it, so the probe is the last case of its run.
static void accept_dead_end(int code) { _exit(code); }

// The caller of the helper above. The trampoline reads the end marker of the
// child frame, so this body stops at the call and the line below it never runs.
// A build that only reads the child result cell runs the line and returns the
// value it chose, which is what the two builds are compared on.
static int accept_dead_end_middle(void) {
  accept_dead_end(DEAD_END_CODE);
  printf("accept noreturn direct middle continued\n");
  return 2;
}

// The outermost caller. The code travels up this chain through two end markers
// and the host, so the value the C side reads is the one the deepest frame
// asked for and not a constant of the first hand off. The line before the call
// is the marker that the case really reached the call.
int em_x11_fork_accept_noreturn_direct(void) {
  forkable_kernel_init();
  printf("accept noreturn direct begin\n");
  accept_dead_end_middle();
  printf("accept noreturn direct continued\n");
  return 1;
}

int em_x11_fork_accept_start(void) {
  accept_payload_size = (int)(sizeof(payload) - 1);
  forkable_kernel_init();
  void *root = accept_main_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_fork_accept_root_exit(void) {
  forkable_kernel_init();
  void *root = accept_root_main_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_fork_accept_nested_exit(void) {
  forkable_kernel_init();
  void *root = accept_nested_main_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_fork_accept_flush_exit(void) {
  forkable_kernel_init();
  void *root = accept_flush_main_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_fork_accept_sigchld_exit(void) {
  forkable_kernel_init();
  void *root = accept_sigchld_main_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_fork_accept_sigchld_pending_exit(void) {
  forkable_kernel_init();
  void *root = accept_sigchld_pending_main_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_fork_accept_sigwait_exit(void) {
  forkable_kernel_init();
  void *root = accept_sigwait_main_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_fork_accept_sigtimedwait_exit(void) {
  forkable_kernel_init();
  void *root = accept_sigtimedwait_main_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_fork_accept_waitid_exit(void) {
  forkable_kernel_init();
  void *root = accept_waitid_main_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_fork_accept_siginfo_exit(void) {
  forkable_kernel_init();
  void *root = accept_siginfo_main_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_fork_accept_group_exit(void) {
  forkable_kernel_init();
  void *root = accept_group_main_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_fork_accept_group_pgrp(void) { return accept_group_pgrp; }
int em_x11_fork_accept_group_sid(void) { return accept_group_sid; }
int em_x11_fork_accept_group_getpgid_self(void) {
  return accept_group_getpgid_self;
}
int em_x11_fork_accept_group_root_setsid(void) {
  return accept_group_root_setsid;
}
int em_x11_fork_accept_group_root_errno(void) {
  return accept_group_root_errno;
}
int em_x11_fork_accept_group_record(void) { return accept_group_record; }
int em_x11_fork_accept_group_session_pid(void) {
  return accept_group_session_pid;
}
int em_x11_fork_accept_group_session_pgrp(void) {
  return accept_group_session_pgrp;
}
int em_x11_fork_accept_group_session_sid(void) {
  return accept_group_session_sid;
}
int em_x11_fork_accept_group_session_reaped(void) {
  return accept_group_session_reaped;
}
int em_x11_fork_accept_group_child(void) { return accept_group_child; }
int em_x11_fork_accept_group_setpgid(void) { return accept_group_setpgid; }
int em_x11_fork_accept_group_getpgid(void) { return accept_group_getpgid; }
int em_x11_fork_accept_group_kill(void) { return accept_group_kill; }
int em_x11_fork_accept_group_info_result(void) {
  return accept_group_info_result;
}
int em_x11_fork_accept_group_info_pid(void) { return accept_group_info_pid; }
int em_x11_fork_accept_group_info_code(void) { return accept_group_info_code; }
int em_x11_fork_accept_group_info_status(void) {
  return accept_group_info_status;
}
int em_x11_fork_accept_group_reaped(void) { return accept_group_reaped; }
int em_x11_fork_accept_group_reaperrno(void) {
  return accept_group_reaperrno;
}

int em_x11_fork_accept_atexit_exit(void) {
  forkable_kernel_init();
  void *root = accept_atexit_main_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_fork_accept_void_exit(void) {
  forkable_kernel_init();
  void *root = accept_void_main_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_fork_accept_typed_exit(void) {
  forkable_kernel_init();
  void *root = accept_typed_main_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_fork_accept_payload_size(void) { return accept_payload_size; }
int em_x11_fork_accept_read_bytes(void) { return accept_read_bytes; }
int em_x11_fork_accept_child_pid(void) { return accept_child_pid; }
int em_x11_fork_accept_reaped_pid(void) { return accept_reaped_pid; }
int em_x11_fork_accept_child_code(void) { return (accept_child_status >> 8) & 0xff; }
int em_x11_fork_accept_child_exited(void) { return WIFEXITED(accept_child_status); }
int em_x11_fork_accept_nested_code(void) { return accept_nested_child_code; }
int em_x11_fork_accept_nested_reaped(void) { return accept_nested_reaped_pid; }
int em_x11_fork_accept_void_reaped(void) { return accept_void_reaped_pid; }
int em_x11_fork_accept_void_code(void) { return accept_void_child_code; }
int em_x11_fork_accept_typed_wide(void) { return accept_typed_wide_ok; }
int em_x11_fork_accept_typed_half(void) { return accept_typed_half_ok; }
int em_x11_fork_accept_typed_text(void) { return accept_typed_text_ok; }
int em_x11_fork_accept_typed_bytes(void) { return accept_typed_bytes; }
int em_x11_fork_accept_flush_reaped(void) { return accept_flush_reaped_pid; }
int em_x11_fork_accept_flush_code(void) { return accept_flush_child_code; }
int em_x11_fork_accept_flush_bytes(void) { return accept_flush_file_bytes; }
const char *em_x11_fork_accept_flush_text(void) { return flush_file_text; }
int em_x11_fork_accept_drop_reaped(void) { return accept_drop_reaped_pid; }
int em_x11_fork_accept_drop_code(void) { return accept_drop_child_code; }
int em_x11_fork_accept_drop_bytes(void) { return accept_drop_file_bytes; }
int em_x11_fork_accept_sigchld_hits(void) { return accept_sigchld_hits; }
int em_x11_fork_accept_sigchld_number(void) { return accept_sigchld_number; }
int em_x11_fork_accept_sigchld_reaped(void) { return accept_sigchld_reaped_pid; }
int em_x11_fork_accept_sigchld_code(void) { return accept_sigchld_child_code; }
int em_x11_fork_accept_sigchld_pending_install(void) {
  return accept_sigchld_pending_install;
}
int em_x11_fork_accept_sigchld_pending_block(void) {
  return accept_sigchld_pending_block;
}
int em_x11_fork_accept_sigchld_pending_masked(void) {
  return accept_sigchld_pending_masked;
}
int em_x11_fork_accept_sigchld_pending_first_reaped(void) {
  return accept_sigchld_pending_first_reaped_pid;
}
int em_x11_fork_accept_sigchld_pending_first_code(void) {
  return accept_sigchld_pending_first_child_code;
}
int em_x11_fork_accept_sigchld_pending_second_reaped(void) {
  return accept_sigchld_pending_second_reaped_pid;
}
int em_x11_fork_accept_sigchld_pending_second_code(void) {
  return accept_sigchld_pending_second_child_code;
}
int em_x11_fork_accept_sigchld_pending_result(void) {
  return accept_sigchld_pending_result;
}
int em_x11_fork_accept_sigchld_pending_member(void) {
  return accept_sigchld_pending_member;
}
int em_x11_fork_accept_sigchld_pending_hits_before(void) {
  return accept_sigchld_pending_hits_before;
}
int em_x11_fork_accept_sigchld_pending_hits_after(void) {
  return accept_sigchld_pending_hits_after;
}
int em_x11_fork_accept_sigchld_pending_number(void) {
  return accept_sigchld_pending_number;
}
int em_x11_fork_accept_sigchld_pending_unblock(void) {
  return accept_sigchld_pending_unblock;
}
int em_x11_fork_accept_sigwait_block(void) { return accept_sigwait_block; }
int em_x11_fork_accept_sigwait_masked(void) { return accept_sigwait_masked; }
int em_x11_fork_accept_sigwait_before(void) { return accept_sigwait_before; }
int em_x11_fork_accept_sigwait_result(void) { return accept_sigwait_result; }
int em_x11_fork_accept_sigwait_number(void) { return accept_sigwait_number; }
int em_x11_fork_accept_sigwait_after(void) { return accept_sigwait_after; }
int em_x11_fork_accept_sigwait_first_reaped(void) {
  return accept_sigwait_first_reaped_pid;
}
int em_x11_fork_accept_sigwait_first_code(void) {
  return accept_sigwait_first_child_code;
}
int em_x11_fork_accept_sigwait_info_result(void) {
  return accept_sigwait_info_result;
}
int em_x11_fork_accept_sigwait_info_signo(void) {
  return accept_sigwait_info_signo;
}
int em_x11_fork_accept_sigwait_info_pid(void) { return accept_sigwait_info_pid; }
int em_x11_fork_accept_sigwait_info_code(void) {
  return accept_sigwait_info_code;
}
int em_x11_fork_accept_sigwait_info_status(void) {
  return accept_sigwait_info_status;
}
int em_x11_fork_accept_sigwait_second_reaped(void) {
  return accept_sigwait_second_reaped_pid;
}
int em_x11_fork_accept_sigwait_second_code(void) {
  return accept_sigwait_second_child_code;
}
int em_x11_fork_accept_sigwait_unblock(void) { return accept_sigwait_unblock; }
int em_x11_fork_accept_sigtimedwait_block(void) {
  return accept_sigtimedwait_block;
}
int em_x11_fork_accept_sigtimedwait_masked(void) {
  return accept_sigtimedwait_masked;
}
int em_x11_fork_accept_sigtimedwait_result(void) {
  return accept_sigtimedwait_result;
}
int em_x11_fork_accept_sigtimedwait_signo(void) {
  return accept_sigtimedwait_signo;
}
int em_x11_fork_accept_sigtimedwait_source(void) {
  return accept_sigtimedwait_source;
}
int em_x11_fork_accept_sigtimedwait_code(void) {
  return accept_sigtimedwait_code;
}
int em_x11_fork_accept_sigtimedwait_status(void) {
  return accept_sigtimedwait_status;
}
int em_x11_fork_accept_sigtimedwait_reaped(void) {
  return accept_sigtimedwait_reaped_pid;
}
int em_x11_fork_accept_sigtimedwait_reaped_code(void) {
  return accept_sigtimedwait_reaped_code;
}
int em_x11_fork_accept_sigtimedwait_zero_result(void) {
  return accept_sigtimedwait_zero_result;
}
int em_x11_fork_accept_sigtimedwait_zero_errno(void) {
  return accept_sigtimedwait_zero_errno;
}
int em_x11_fork_accept_sigtimedwait_short_result(void) {
  return accept_sigtimedwait_short_result;
}
int em_x11_fork_accept_sigtimedwait_short_errno(void) {
  return accept_sigtimedwait_short_errno;
}
int em_x11_fork_accept_sigtimedwait_short_elapsed(void) {
  return accept_sigtimedwait_short_elapsed;
}
int em_x11_fork_accept_sigtimedwait_unblock(void) {
  return accept_sigtimedwait_unblock;
}
int em_x11_fork_accept_waitid_stop_pid(void) { return accept_waitid_stop_pid; }
int em_x11_fork_accept_waitid_stop_status(void) {
  return accept_waitid_stop_status;
}
int em_x11_fork_accept_waitid_stop_stopped(void) {
  return accept_waitid_stop_stopped;
}
int em_x11_fork_accept_waitid_stop_signal(void) {
  return accept_waitid_stop_signal;
}
int em_x11_fork_accept_waitid_continue_result(void) {
  return accept_waitid_continue_result;
}
int em_x11_fork_accept_waitid_continue_pid(void) {
  return accept_waitid_continue_pid;
}
int em_x11_fork_accept_waitid_continue_errno(void) {
  return accept_waitid_continue_errno;
}
int em_x11_fork_accept_waitid_continue_status(void) {
  return accept_waitid_continue_status;
}
int em_x11_fork_accept_waitid_final_pid(void) { return accept_waitid_final_pid; }
int em_x11_fork_accept_waitid_final_code(void) {
  return accept_waitid_final_code;
}
int em_x11_fork_accept_waitid_info_result(void) {
  return accept_waitid_info_result;
}
int em_x11_fork_accept_waitid_info_signo(void) {
  return accept_waitid_info_signo;
}
int em_x11_fork_accept_waitid_info_pid(void) { return accept_waitid_info_pid; }
int em_x11_fork_accept_waitid_info_code(void) { return accept_waitid_info_code; }
int em_x11_fork_accept_waitid_info_status(void) {
  return accept_waitid_info_status;
}
int em_x11_fork_accept_waitid_reaped_pid(void) {
  return accept_waitid_reaped_pid;
}
int em_x11_fork_accept_waitid_reaped_errno(void) {
  return accept_waitid_reaped_errno;
}
int em_x11_fork_accept_waitid_nowait_result(void) {
  return accept_waitid_nowait_result;
}
int em_x11_fork_accept_waitid_nowait_pid(void) {
  return accept_waitid_nowait_pid;
}
int em_x11_fork_accept_waitid_nowait_code(void) {
  return accept_waitid_nowait_code;
}
int em_x11_fork_accept_waitid_nowait_status(void) {
  return accept_waitid_nowait_status;
}
int em_x11_fork_accept_waitid_nowait_reaped(void) {
  return accept_waitid_nowait_reaped_pid;
}
int em_x11_fork_accept_siginfo_install(void) {
  return accept_siginfo_install;
}
int em_x11_fork_accept_siginfo_calls(void) { return accept_siginfo_calls; }
int em_x11_fork_accept_siginfo_signo(void) { return accept_siginfo_signo; }
int em_x11_fork_accept_siginfo_source(void) { return accept_siginfo_source; }
int em_x11_fork_accept_siginfo_code(void) { return accept_siginfo_code; }
int em_x11_fork_accept_siginfo_status(void) { return accept_siginfo_status; }
int em_x11_fork_accept_siginfo_frame_magic(void) {
  return accept_siginfo_frame_magic;
}
int em_x11_fork_accept_siginfo_frame_flags(void) {
  return accept_siginfo_frame_flags;
}
int em_x11_fork_accept_siginfo_context_null(void) {
  return accept_siginfo_context_null;
}
int em_x11_fork_accept_siginfo_sigreturn(void) {
  return accept_siginfo_sigreturn;
}
int em_x11_fork_accept_siginfo_chld_blocked(void) {
  return accept_siginfo_chld_blocked;
}
int em_x11_fork_accept_siginfo_usr1_blocked(void) {
  return accept_siginfo_usr1_blocked;
}
int em_x11_fork_accept_siginfo_bad_result(void) {
  return accept_siginfo_bad_result;
}
int em_x11_fork_accept_siginfo_bad_errno(void) {
  return accept_siginfo_bad_errno;
}
int em_x11_fork_accept_siginfo_reaped(void) { return accept_siginfo_reaped; }
int em_x11_fork_accept_siginfo_reaped_code(void) {
  return accept_siginfo_reaped_code;
}
int em_x11_fork_accept_atexit_first_reaped(void) {
  return accept_atexit_first_reaped_pid;
}
int em_x11_fork_accept_atexit_first_code(void) {
  return accept_atexit_first_child_code;
}
int em_x11_fork_accept_atexit_again_reaped(void) {
  return accept_atexit_again_reaped_pid;
}
int em_x11_fork_accept_atexit_again_code(void) {
  return accept_atexit_again_child_code;
}
int em_x11_fork_accept_atexit_drop_reaped(void) {
  return accept_atexit_drop_reaped_pid;
}
int em_x11_fork_accept_atexit_drop_code(void) {
  return accept_atexit_drop_child_code;
}
int em_x11_fork_accept_atexit_count_after_first(void) {
  return accept_atexit_count_after_first;
}
int em_x11_fork_accept_atexit_count_after_again(void) {
  return accept_atexit_count_after_again;
}
int em_x11_fork_accept_atexit_count_after_drop(void) {
  return accept_atexit_count_after_drop;
}
int em_x11_fork_accept_kill_exit(void) {
  forkable_kernel_init();
  void *root = accept_kill_main_coro(0);
  return forkable_kernel_run(root);
}
int em_x11_fork_accept_kill_stop_pid(void) { return accept_kill_stop_pid; }
int em_x11_fork_accept_kill_stop_stopped(void) {
  return accept_kill_stop_stopped;
}
int em_x11_fork_accept_kill_stop_signal(void) {
  return accept_kill_stop_signal;
}
int em_x11_fork_accept_kill_result(void) { return accept_kill_result; }
int em_x11_fork_accept_kill_pid(void) { return accept_kill_pid; }
int em_x11_fork_accept_kill_signaled(void) { return accept_kill_signaled; }
int em_x11_fork_accept_kill_term(void) { return accept_kill_term; }
int em_x11_fork_accept_kill_stopped_again(void) {
  return accept_kill_stopped_again;
}
int em_x11_fork_accept_kill_untaken_result(void) {
  return accept_kill_untaken_result;
}
int em_x11_fork_accept_kill_untaken_pid(void) { return accept_kill_untaken_pid; }
int em_x11_fork_accept_kill_untaken_signaled(void) {
  return accept_kill_untaken_signaled;
}
int em_x11_fork_accept_kill_untaken_term(void) {
  return accept_kill_untaken_term;
}
int em_x11_fork_accept_kill_untaken_stopped(void) {
  return accept_kill_untaken_stopped;
}
int em_x11_fork_accept_kill_info_result(void) {
  return accept_kill_info_result;
}
int em_x11_fork_accept_kill_info_code(void) { return accept_kill_info_code; }
int em_x11_fork_accept_kill_info_status(void) {
  return accept_kill_info_status;
}
int em_x11_fork_accept_kill_gone_result(void) {
  return accept_kill_gone_result;
}
int em_x11_fork_accept_kill_gone_errno(void) { return accept_kill_gone_errno; }
int em_x11_fork_accept_kill_install_result(void) {
  return accept_kill_install_result;
}
int em_x11_fork_accept_kill_install_errno(void) {
  return accept_kill_install_errno;
}
int em_x11_fork_accept_kill_blocked(void) { return accept_kill_blocked; }
int em_x11_fork_accept_kill_stop_blocked(void) {
  return accept_kill_stop_blocked;
}
int em_x11_fork_accept_sleep_exit(void) {
  forkable_kernel_init();
  void *root = accept_sleep_main_coro(0);
  return forkable_kernel_run(root);
}
int em_x11_fork_accept_sleep_result(void) { return accept_sleep_result; }
int em_x11_fork_accept_sleep_errno(void) { return accept_sleep_errno; }
int em_x11_fork_accept_sleep_elapsed(void) { return accept_sleep_elapsed; }
int em_x11_fork_accept_sleep_passes(void) { return accept_sleep_passes; }
int em_x11_fork_accept_sleep_calls(void) { return accept_sleep_calls; }
int em_x11_fork_accept_sleep_total(void) { return accept_sleep_total; }

int em_x11_fork_accept_wide_exit(void) {
  forkable_kernel_init();
  void *root = accept_wide_main_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_fork_accept_double_exit(void) {
  forkable_kernel_init();
  void *root = accept_double_main_coro(0);
  return forkable_kernel_run(root);
}

// A worker reached through a function pointer. The candidate table gives the
// indirect site one target, so the caller parks on this frame and the kernel
// schedules it. The fork below then runs in a frame the kernel owns, and both
// branches of the call run. The parent branch reads the pipe and reaps, and the
// child branch writes and leaves, so one run shows both.
int accept_indirect_worker(int initial) {
  if (initial < 0) {
    return 4;
  }
  int descriptors[2];
  if (pipe(descriptors) != 0) {
    return 3;
  }
  int pid = fork();
  if (pid == 0) {
    close(descriptors[0]);
    int size = (int)(sizeof(indirect_payload) - 1);
    int written = 0;
    while (written < size) {
      int chunk = write(descriptors[1], indirect_payload + written,
                        size - written);
      if (chunk <= 0) {
        break;
      }
      written += chunk;
    }
    close(descriptors[1]);
    _exit(INDIRECT_CHILD_CODE);
  }
  if (pid < 0) {
    return 2;
  }
  accept_indirect_child_pid = pid;
  close(descriptors[1]);
  int total = 0;
  int chunk = 0;
  while ((chunk = read(descriptors[0], accept_indirect_buffer + total,
                       ACCEPT_BUFFER_SIZE - total)) > 0) {
    total += chunk;
  }
  close(descriptors[0]);
  accept_indirect_read_bytes = total;
  int status = 0;
  accept_indirect_reaped_pid = waitpid(pid, &status, 0);
  accept_indirect_child_code = (status >> 8) & 0xff;
  accept_indirect_parent_ran = 1;
  return 0;
}

int accept_indirect_main(int initial) {
  accept_indirect_payload_size = (int)(sizeof(indirect_payload) - 1);
  int (*worker)(int) = accept_indirect_worker;
  accept_indirect_worker_result = worker(initial);
  return 0;
}

// A second candidate of the same type, so the site has to compare more than one
// target and build a trampoline for each. The global pointer keeps its address
// taken and the fork path keeps it suspendable, and no code calls it.
int accept_indirect_other(int initial) {
  if (initial == 99) {
    int pid = fork();
    if (pid == 0) {
      _exit(0);
    }
    waitpid(pid, 0, 0);
  }
  return 6;
}

int (*accept_indirect_other_pointer)(int) = accept_indirect_other;

int em_x11_fork_accept_indirect_exit(void) {
  forkable_kernel_init();
  void *root = accept_indirect_main_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_fork_accept_indirect_worker_result(void) {
  return accept_indirect_worker_result;
}

int em_x11_fork_accept_indirect_child_pid(void) {
  return accept_indirect_child_pid;
}

int em_x11_fork_accept_indirect_reaped(void) { return accept_indirect_reaped_pid; }
int em_x11_fork_accept_indirect_code(void) { return accept_indirect_child_code; }
int em_x11_fork_accept_indirect_parent(void) { return accept_indirect_parent_ran; }
int em_x11_fork_accept_indirect_bytes(void) { return accept_indirect_read_bytes; }
int em_x11_fork_accept_indirect_wanted(void) {
  return accept_indirect_payload_size;
}
const char *em_x11_fork_accept_indirect_text(void) {
  return accept_indirect_buffer;
}

long long em_x11_fork_accept_root_word(void) {
  return forkable_kernel_root_result_word();
}

const char *em_x11_fork_accept_text(void) { return read_buffer; }
