#include <stdio.h>

extern int em_x11_fork_accept_start(void);
extern int em_x11_fork_accept_payload_size(void);
extern int em_x11_fork_accept_read_bytes(void);
extern int em_x11_fork_accept_child_pid(void);
extern int em_x11_fork_accept_reaped_pid(void);
extern int em_x11_fork_accept_child_code(void);
extern int em_x11_fork_accept_child_exited(void);
extern int em_x11_fork_accept_nested_code(void);
extern int em_x11_fork_accept_nested_reaped(void);
extern const char *em_x11_fork_accept_text(void);
extern int em_x11_fork_accept_root_exit(void);
extern int em_x11_fork_accept_nested_exit(void);
extern int em_x11_fork_accept_flush_exit(void);
extern int em_x11_fork_accept_flush_reaped(void);
extern int em_x11_fork_accept_flush_code(void);
extern int em_x11_fork_accept_flush_bytes(void);
extern const char *em_x11_fork_accept_flush_text(void);
extern int em_x11_fork_accept_drop_reaped(void);
extern int em_x11_fork_accept_drop_code(void);
extern int em_x11_fork_accept_drop_bytes(void);
extern int em_x11_fork_accept_sigchld_exit(void);
extern int em_x11_fork_accept_sigchld_hits(void);
extern int em_x11_fork_accept_sigchld_number(void);
extern int em_x11_fork_accept_sigchld_reaped(void);
extern int em_x11_fork_accept_sigchld_code(void);
extern int em_x11_fork_accept_sigchld_pending_exit(void);
extern int em_x11_fork_accept_sigchld_pending_install(void);
extern int em_x11_fork_accept_sigchld_pending_block(void);
extern int em_x11_fork_accept_sigchld_pending_masked(void);
extern int em_x11_fork_accept_sigchld_pending_first_reaped(void);
extern int em_x11_fork_accept_sigchld_pending_first_code(void);
extern int em_x11_fork_accept_sigchld_pending_second_reaped(void);
extern int em_x11_fork_accept_sigchld_pending_second_code(void);
extern int em_x11_fork_accept_sigchld_pending_result(void);
extern int em_x11_fork_accept_sigchld_pending_member(void);
extern int em_x11_fork_accept_sigchld_pending_hits_before(void);
extern int em_x11_fork_accept_sigchld_pending_hits_after(void);
extern int em_x11_fork_accept_sigchld_pending_number(void);
extern int em_x11_fork_accept_sigchld_pending_unblock(void);
extern int em_x11_fork_accept_sigwait_exit(void);
extern int em_x11_fork_accept_sigwait_block(void);
extern int em_x11_fork_accept_sigwait_masked(void);
extern int em_x11_fork_accept_sigwait_before(void);
extern int em_x11_fork_accept_sigwait_result(void);
extern int em_x11_fork_accept_sigwait_number(void);
extern int em_x11_fork_accept_sigwait_after(void);
extern int em_x11_fork_accept_sigwait_first_reaped(void);
extern int em_x11_fork_accept_sigwait_first_code(void);
extern int em_x11_fork_accept_sigwait_info_result(void);
extern int em_x11_fork_accept_sigwait_info_signo(void);
extern int em_x11_fork_accept_sigwait_info_pid(void);
extern int em_x11_fork_accept_sigwait_info_code(void);
extern int em_x11_fork_accept_sigwait_info_status(void);
extern int em_x11_fork_accept_sigwait_second_reaped(void);
extern int em_x11_fork_accept_sigwait_second_code(void);
extern int em_x11_fork_accept_sigwait_unblock(void);
extern int em_x11_fork_accept_sigtimedwait_exit(void);
extern int em_x11_fork_accept_sigtimedwait_block(void);
extern int em_x11_fork_accept_sigtimedwait_masked(void);
extern int em_x11_fork_accept_sigtimedwait_result(void);
extern int em_x11_fork_accept_sigtimedwait_signo(void);
extern int em_x11_fork_accept_sigtimedwait_source(void);
extern int em_x11_fork_accept_sigtimedwait_code(void);
extern int em_x11_fork_accept_sigtimedwait_status(void);
extern int em_x11_fork_accept_sigtimedwait_reaped(void);
extern int em_x11_fork_accept_sigtimedwait_reaped_code(void);
extern int em_x11_fork_accept_sigtimedwait_zero_result(void);
extern int em_x11_fork_accept_sigtimedwait_zero_errno(void);
extern int em_x11_fork_accept_sigtimedwait_short_result(void);
extern int em_x11_fork_accept_sigtimedwait_short_errno(void);
extern int em_x11_fork_accept_sigtimedwait_short_elapsed(void);
extern int em_x11_fork_accept_sigtimedwait_unblock(void);
extern int em_x11_fork_accept_waitid_exit(void);
extern int em_x11_fork_accept_waitid_stop_pid(void);
extern int em_x11_fork_accept_waitid_stop_status(void);
extern int em_x11_fork_accept_waitid_stop_stopped(void);
extern int em_x11_fork_accept_waitid_stop_signal(void);
extern int em_x11_fork_accept_waitid_continue_result(void);
extern int em_x11_fork_accept_waitid_continue_pid(void);
extern int em_x11_fork_accept_waitid_continue_errno(void);
extern int em_x11_fork_accept_waitid_continue_status(void);
extern int em_x11_fork_accept_waitid_final_pid(void);
extern int em_x11_fork_accept_waitid_final_code(void);
extern int em_x11_fork_accept_waitid_info_result(void);
extern int em_x11_fork_accept_waitid_info_signo(void);
extern int em_x11_fork_accept_waitid_info_pid(void);
extern int em_x11_fork_accept_waitid_info_code(void);
extern int em_x11_fork_accept_waitid_info_status(void);
extern int em_x11_fork_accept_waitid_reaped_pid(void);
extern int em_x11_fork_accept_waitid_reaped_errno(void);
extern int em_x11_fork_accept_waitid_nowait_result(void);
extern int em_x11_fork_accept_waitid_nowait_pid(void);
extern int em_x11_fork_accept_waitid_nowait_code(void);
extern int em_x11_fork_accept_waitid_nowait_status(void);
extern int em_x11_fork_accept_waitid_nowait_reaped(void);

extern int em_x11_fork_accept_siginfo_exit(void);
extern int em_x11_fork_accept_siginfo_install(void);
extern int em_x11_fork_accept_siginfo_calls(void);
extern int em_x11_fork_accept_siginfo_signo(void);
extern int em_x11_fork_accept_siginfo_source(void);
extern int em_x11_fork_accept_siginfo_code(void);
extern int em_x11_fork_accept_siginfo_status(void);
extern int em_x11_fork_accept_siginfo_frame_magic(void);
extern int em_x11_fork_accept_siginfo_frame_flags(void);
extern int em_x11_fork_accept_siginfo_context_null(void);
extern int em_x11_fork_accept_siginfo_sigreturn(void);
extern int em_x11_fork_accept_siginfo_chld_blocked(void);
extern int em_x11_fork_accept_siginfo_usr1_blocked(void);
extern int em_x11_fork_accept_siginfo_bad_result(void);
extern int em_x11_fork_accept_siginfo_bad_errno(void);
extern int em_x11_fork_accept_siginfo_reaped(void);
extern int em_x11_fork_accept_siginfo_reaped_code(void);

extern int em_x11_fork_accept_group_exit(void);
extern int em_x11_fork_accept_group_pgrp(void);
extern int em_x11_fork_accept_group_sid(void);
extern int em_x11_fork_accept_group_getpgid_self(void);
extern int em_x11_fork_accept_group_root_setsid(void);
extern int em_x11_fork_accept_group_root_errno(void);
extern int em_x11_fork_accept_group_record(void);
extern int em_x11_fork_accept_group_session_pid(void);
extern int em_x11_fork_accept_group_session_pgrp(void);
extern int em_x11_fork_accept_group_session_sid(void);
extern int em_x11_fork_accept_group_session_reaped(void);
extern int em_x11_fork_accept_group_child(void);
extern int em_x11_fork_accept_group_setpgid(void);
extern int em_x11_fork_accept_group_getpgid(void);
extern int em_x11_fork_accept_group_kill(void);
extern int em_x11_fork_accept_group_info_result(void);
extern int em_x11_fork_accept_group_info_pid(void);
extern int em_x11_fork_accept_group_info_code(void);
extern int em_x11_fork_accept_group_info_status(void);
extern int em_x11_fork_accept_group_reaped(void);
extern int em_x11_fork_accept_group_reaperrno(void);
extern int em_x11_fork_accept_atexit_exit(void);
extern int em_x11_fork_accept_atexit_first_reaped(void);
extern int em_x11_fork_accept_atexit_first_code(void);
extern int em_x11_fork_accept_atexit_again_reaped(void);
extern int em_x11_fork_accept_atexit_again_code(void);
extern int em_x11_fork_accept_atexit_drop_reaped(void);
extern int em_x11_fork_accept_atexit_drop_code(void);
extern int em_x11_fork_accept_atexit_count_after_first(void);
extern int em_x11_fork_accept_atexit_count_after_again(void);
extern int em_x11_fork_accept_atexit_count_after_drop(void);
extern int em_x11_fork_accept_void_exit(void);
extern int em_x11_fork_accept_void_reaped(void);
extern int em_x11_fork_accept_void_code(void);
extern int em_x11_fork_accept_typed_exit(void);
extern int em_x11_fork_accept_typed_wide(void);
extern int em_x11_fork_accept_typed_half(void);
extern int em_x11_fork_accept_typed_text(void);
extern int em_x11_fork_accept_typed_bytes(void);
extern int em_x11_fork_accept_kill_exit(void);
extern int em_x11_fork_accept_kill_stop_pid(void);
extern int em_x11_fork_accept_kill_stop_stopped(void);
extern int em_x11_fork_accept_kill_stop_signal(void);
extern int em_x11_fork_accept_kill_result(void);
extern int em_x11_fork_accept_kill_pid(void);
extern int em_x11_fork_accept_kill_signaled(void);
extern int em_x11_fork_accept_kill_term(void);
extern int em_x11_fork_accept_kill_stopped_again(void);
extern int em_x11_fork_accept_kill_untaken_result(void);
extern int em_x11_fork_accept_kill_untaken_pid(void);
extern int em_x11_fork_accept_kill_untaken_signaled(void);
extern int em_x11_fork_accept_kill_untaken_term(void);
extern int em_x11_fork_accept_kill_untaken_stopped(void);
extern int em_x11_fork_accept_kill_info_result(void);
extern int em_x11_fork_accept_kill_info_code(void);
extern int em_x11_fork_accept_kill_info_status(void);
extern int em_x11_fork_accept_kill_gone_result(void);
extern int em_x11_fork_accept_kill_gone_errno(void);
extern int em_x11_fork_accept_kill_install_result(void);
extern int em_x11_fork_accept_kill_install_errno(void);
extern int em_x11_fork_accept_kill_blocked(void);
extern int em_x11_fork_accept_kill_stop_blocked(void);
extern int em_x11_fork_accept_sleep_exit(void);
extern int em_x11_fork_accept_sleep_result(void);
extern int em_x11_fork_accept_sleep_errno(void);
extern int em_x11_fork_accept_sleep_elapsed(void);
extern int em_x11_fork_accept_sleep_passes(void);
extern int em_x11_fork_accept_sleep_calls(void);
extern int em_x11_fork_accept_sleep_total(void);
extern int em_x11_fork_accept_wide_exit(void);
extern int em_x11_fork_accept_double_exit(void);
extern long long em_x11_fork_accept_root_word(void);
extern int em_x11_fork_accept_noreturn_direct(void);
extern int em_x11_fork_accept_indirect_exit(void);
extern int em_x11_fork_accept_indirect_worker_result(void);
extern int em_x11_fork_accept_indirect_child_pid(void);
extern int em_x11_fork_accept_indirect_reaped(void);
extern int em_x11_fork_accept_indirect_code(void);
extern int em_x11_fork_accept_indirect_parent(void);
extern int em_x11_fork_accept_indirect_bytes(void);
extern int em_x11_fork_accept_indirect_wanted(void);
extern const char *em_x11_fork_accept_indirect_text(void);

int main(int argc, char **argv) {
  // The void helper case runs the whole kernel in one node invocation and the
  // script reads the run result, so the mode travels as the first argument.
  if (argc > 1 && argv[1][0] == 'v') {
    printf("accept void exit run %d child %d code %d\n",
           em_x11_fork_accept_void_exit(), em_x11_fork_accept_void_reaped(),
           em_x11_fork_accept_void_code());
    printf("accept void exit returned\n");
    return 0;
  }
  // The directly called noreturn frame leaves an exit request behind, because
  // no kernel turn consumes it. That case runs alone, so it cannot reach a
  // later run of the same instance. This function is part of the caller chain
  // the end marker unwinds, so only the lines the probe prints itself are
  // visible here, and the same is true of a real exit. The exit code reaches the
  // module return value, so the shell sees the number the deepest frame asked
  // for.
  if (argc > 1 && argv[1][0] == 'n') {
    printf("accept noreturn direct run %d\n",
           em_x11_fork_accept_noreturn_direct());
    printf("accept noreturn direct returned\n");
    return 0;
  }
  int root = em_x11_fork_accept_start();
  printf("accept root exit %d\n", root);
  printf("accept child pid %d reaped %d\n", em_x11_fork_accept_child_pid(),
         em_x11_fork_accept_reaped_pid());
  printf("accept child exited %d code %d\n",
         em_x11_fork_accept_child_exited(), em_x11_fork_accept_child_code());
  printf("accept pipe bytes %d of %d\n", em_x11_fork_accept_read_bytes(),
         em_x11_fork_accept_payload_size());
  printf("accept pipe text %s", em_x11_fork_accept_text());
  printf("accept root exit run %d\n", em_x11_fork_accept_root_exit());
  printf("accept nested exit run %d child %d code %d\n",
         em_x11_fork_accept_nested_exit(), em_x11_fork_accept_nested_reaped(),
         em_x11_fork_accept_nested_code());
  printf("accept typed run %d wide %d half %d text %d bytes %d\n",
         em_x11_fork_accept_typed_exit(), em_x11_fork_accept_typed_wide(),
         em_x11_fork_accept_typed_half(), em_x11_fork_accept_typed_text(),
         em_x11_fork_accept_typed_bytes());
  printf("accept flush exit run %d child %d code %d bytes %d text %s\n",
         em_x11_fork_accept_flush_exit(), em_x11_fork_accept_flush_reaped(),
         em_x11_fork_accept_flush_code(), em_x11_fork_accept_flush_bytes(),
         em_x11_fork_accept_flush_text());
  printf("accept drop exit child %d code %d bytes %d\n",
         em_x11_fork_accept_drop_reaped(), em_x11_fork_accept_drop_code(),
         em_x11_fork_accept_drop_bytes());
  printf("accept sigchld exit run %d hits %d number %d child %d code %d\n",
         em_x11_fork_accept_sigchld_exit(),
         em_x11_fork_accept_sigchld_hits(),
         em_x11_fork_accept_sigchld_number(),
         em_x11_fork_accept_sigchld_reaped(),
         em_x11_fork_accept_sigchld_code());
  printf("accept sigchld pending run %d install %d block %d masked %d "
         "child %d code %d child2 %d code2 %d pending %d member %d "
         "early %d later %d number %d unblock %d\n",
         em_x11_fork_accept_sigchld_pending_exit(),
         em_x11_fork_accept_sigchld_pending_install(),
         em_x11_fork_accept_sigchld_pending_block(),
         em_x11_fork_accept_sigchld_pending_masked(),
         em_x11_fork_accept_sigchld_pending_first_reaped(),
         em_x11_fork_accept_sigchld_pending_first_code(),
         em_x11_fork_accept_sigchld_pending_second_reaped(),
         em_x11_fork_accept_sigchld_pending_second_code(),
         em_x11_fork_accept_sigchld_pending_result(),
         em_x11_fork_accept_sigchld_pending_member(),
         em_x11_fork_accept_sigchld_pending_hits_before(),
         em_x11_fork_accept_sigchld_pending_hits_after(),
         em_x11_fork_accept_sigchld_pending_number(),
         em_x11_fork_accept_sigchld_pending_unblock());
  printf("accept sigwait run %d block %d masked %d before %d wait %d "
         "number %d after %d child %d code %d info %d signo %d source %d "
         "sourcecode %d sourcestatus %d child2 %d code2 %d unblock %d\n",
         em_x11_fork_accept_sigwait_exit(),
         em_x11_fork_accept_sigwait_block(),
         em_x11_fork_accept_sigwait_masked(),
         em_x11_fork_accept_sigwait_before(),
         em_x11_fork_accept_sigwait_result(),
         em_x11_fork_accept_sigwait_number(),
         em_x11_fork_accept_sigwait_after(),
         em_x11_fork_accept_sigwait_first_reaped(),
         em_x11_fork_accept_sigwait_first_code(),
         em_x11_fork_accept_sigwait_info_result(),
         em_x11_fork_accept_sigwait_info_signo(),
         em_x11_fork_accept_sigwait_info_pid(),
         em_x11_fork_accept_sigwait_info_code(),
         em_x11_fork_accept_sigwait_info_status(),
         em_x11_fork_accept_sigwait_second_reaped(),
         em_x11_fork_accept_sigwait_second_code(),
         em_x11_fork_accept_sigwait_unblock());
  printf("accept sigtimedwait run %d block %d masked %d wait %d signo %d "
         "source %d code %d status %d child %d childcode %d zero %d "
         "zeroerrno %d short %d shorterrno %d elapsed %d unblock %d\n",
         em_x11_fork_accept_sigtimedwait_exit(),
         em_x11_fork_accept_sigtimedwait_block(),
         em_x11_fork_accept_sigtimedwait_masked(),
         em_x11_fork_accept_sigtimedwait_result(),
         em_x11_fork_accept_sigtimedwait_signo(),
         em_x11_fork_accept_sigtimedwait_source(),
         em_x11_fork_accept_sigtimedwait_code(),
         em_x11_fork_accept_sigtimedwait_status(),
         em_x11_fork_accept_sigtimedwait_reaped(),
         em_x11_fork_accept_sigtimedwait_reaped_code(),
         em_x11_fork_accept_sigtimedwait_zero_result(),
         em_x11_fork_accept_sigtimedwait_zero_errno(),
         em_x11_fork_accept_sigtimedwait_short_result(),
         em_x11_fork_accept_sigtimedwait_short_errno(),
         em_x11_fork_accept_sigtimedwait_short_elapsed(),
         em_x11_fork_accept_sigtimedwait_unblock());
  printf("accept waitid run %d stop %d status %d stopped %d stopsig %d "
         "cont %d contpid %d contstatus %d conterrno %d final %d finalcode %d info %d "
         "signo %d infopid %d code %d statusinfo %d reaped %d reaperrno %d "
         "nowait %d nowaitpid %d nowaitcode %d nowaitstatus %d "
         "nowaitreaped %d\n",
         em_x11_fork_accept_waitid_exit(),
         em_x11_fork_accept_waitid_stop_pid(),
         em_x11_fork_accept_waitid_stop_status(),
         em_x11_fork_accept_waitid_stop_stopped(),
         em_x11_fork_accept_waitid_stop_signal(),
         em_x11_fork_accept_waitid_continue_result(),
         em_x11_fork_accept_waitid_continue_pid(),
         em_x11_fork_accept_waitid_continue_status(),
         em_x11_fork_accept_waitid_continue_errno(),
         em_x11_fork_accept_waitid_final_pid(),
         em_x11_fork_accept_waitid_final_code(),
         em_x11_fork_accept_waitid_info_result(),
         em_x11_fork_accept_waitid_info_signo(),
         em_x11_fork_accept_waitid_info_pid(),
         em_x11_fork_accept_waitid_info_code(),
         em_x11_fork_accept_waitid_info_status(),
         em_x11_fork_accept_waitid_reaped_pid(),
         em_x11_fork_accept_waitid_reaped_errno(),
         em_x11_fork_accept_waitid_nowait_result(),
         em_x11_fork_accept_waitid_nowait_pid(),
         em_x11_fork_accept_waitid_nowait_code(),
         em_x11_fork_accept_waitid_nowait_status(),
         em_x11_fork_accept_waitid_nowait_reaped());
  printf("accept siginfo run %d install %d calls %d signo %d source %d "
         "code %d hstatus %d frame %d flags %d null %d sigret %d "
         "chldblocked %d usr1blocked %d bad %d baderrno %d reaped %d "
         "reapedcode %d\n",
         em_x11_fork_accept_siginfo_exit(),
         em_x11_fork_accept_siginfo_install(),
         em_x11_fork_accept_siginfo_calls(),
         em_x11_fork_accept_siginfo_signo(),
         em_x11_fork_accept_siginfo_source(),
         em_x11_fork_accept_siginfo_code(),
         em_x11_fork_accept_siginfo_status(),
         em_x11_fork_accept_siginfo_frame_magic(),
         em_x11_fork_accept_siginfo_frame_flags(),
         em_x11_fork_accept_siginfo_context_null(),
         em_x11_fork_accept_siginfo_sigreturn(),
         em_x11_fork_accept_siginfo_chld_blocked(),
         em_x11_fork_accept_siginfo_usr1_blocked(),
         em_x11_fork_accept_siginfo_bad_result(),
         em_x11_fork_accept_siginfo_bad_errno(),
         em_x11_fork_accept_siginfo_reaped(),
         em_x11_fork_accept_siginfo_reaped_code());
  printf("accept group run %d pgrp %d sid %d self %d rootsetsid %d "
         "rooterrno %d record %d spid %d spgrp %d ssid %d sreaped %d "
         "child %d setpgid %d getpgid %d kill %d info %d infopid %d "
         "infocode %d infostatus %d reaped %d reaperrno %d\n",
         em_x11_fork_accept_group_exit(),
         em_x11_fork_accept_group_pgrp(),
         em_x11_fork_accept_group_sid(),
         em_x11_fork_accept_group_getpgid_self(),
         em_x11_fork_accept_group_root_setsid(),
         em_x11_fork_accept_group_root_errno(),
         em_x11_fork_accept_group_record(),
         em_x11_fork_accept_group_session_pid(),
         em_x11_fork_accept_group_session_pgrp(),
         em_x11_fork_accept_group_session_sid(),
         em_x11_fork_accept_group_session_reaped(),
         em_x11_fork_accept_group_child(),
         em_x11_fork_accept_group_setpgid(),
         em_x11_fork_accept_group_getpgid(),
         em_x11_fork_accept_group_kill(),
         em_x11_fork_accept_group_info_result(),
         em_x11_fork_accept_group_info_pid(),
         em_x11_fork_accept_group_info_code(),
         em_x11_fork_accept_group_info_status(),
         em_x11_fork_accept_group_reaped(),
         em_x11_fork_accept_group_reaperrno());
  printf("accept atexit exit run %d child %d code %d count %d\n",
         em_x11_fork_accept_atexit_exit(),
         em_x11_fork_accept_atexit_first_reaped(),
         em_x11_fork_accept_atexit_first_code(),
         em_x11_fork_accept_atexit_count_after_first());
  printf("accept atexit again child %d code %d count %d\n",
         em_x11_fork_accept_atexit_again_reaped(),
         em_x11_fork_accept_atexit_again_code(),
         em_x11_fork_accept_atexit_count_after_again());
  printf("accept atexit drop child %d code %d count %d\n",
         em_x11_fork_accept_atexit_drop_reaped(),
         em_x11_fork_accept_atexit_drop_code(),
         em_x11_fork_accept_atexit_count_after_drop());
  printf("accept kill run %d stop %d stopped %d stopsig %d kill %d "
         "pid %d signaled %d term %d stopped2 %d untaken %d untakenpid %d "
         "untakensig %d untakenterm %d untakenstopped %d info %d infocode %d "
         "infostatus %d gone %d goneerrno %d install %d installerrno %d "
         "blocked %d stopblocked %d\n",
         em_x11_fork_accept_kill_exit(),
         em_x11_fork_accept_kill_stop_pid(),
         em_x11_fork_accept_kill_stop_stopped(),
         em_x11_fork_accept_kill_stop_signal(),
         em_x11_fork_accept_kill_result(),
         em_x11_fork_accept_kill_pid(),
         em_x11_fork_accept_kill_signaled(),
         em_x11_fork_accept_kill_term(),
         em_x11_fork_accept_kill_stopped_again(),
         em_x11_fork_accept_kill_untaken_result(),
         em_x11_fork_accept_kill_untaken_pid(),
         em_x11_fork_accept_kill_untaken_signaled(),
         em_x11_fork_accept_kill_untaken_term(),
         em_x11_fork_accept_kill_untaken_stopped(),
         em_x11_fork_accept_kill_info_result(),
         em_x11_fork_accept_kill_info_code(),
         em_x11_fork_accept_kill_info_status(),
         em_x11_fork_accept_kill_gone_result(),
         em_x11_fork_accept_kill_gone_errno(),
         em_x11_fork_accept_kill_install_result(),
         em_x11_fork_accept_kill_install_errno(),
         em_x11_fork_accept_kill_blocked(),
         em_x11_fork_accept_kill_stop_blocked());
  printf("accept sleep run %d result %d errno %d elapsed %d passes %d "
         "calls %d sleep %d\n",
         em_x11_fork_accept_sleep_exit(),
         em_x11_fork_accept_sleep_result(),
         em_x11_fork_accept_sleep_errno(),
         em_x11_fork_accept_sleep_elapsed(),
         em_x11_fork_accept_sleep_passes(),
         em_x11_fork_accept_sleep_calls(),
         em_x11_fork_accept_sleep_total());
  // The run and the word readback are separate statements, because one writes
  // and the next reads the same kernel variable and argument order is not
  // fixed.
  int wide_status = em_x11_fork_accept_wide_exit();
  long long wide_word = em_x11_fork_accept_root_word();
  printf("accept wide root run %d word %lld\n", wide_status, wide_word);
  int double_status = em_x11_fork_accept_double_exit();
  long long double_word = em_x11_fork_accept_root_word();
  printf("accept double root run %d word %lld\n", double_status, double_word);
  int indirect_status = em_x11_fork_accept_indirect_exit();
  printf("accept indirect run %d worker %d child %d code %d parent %d "
         "bytes %d of %d\n",
         indirect_status, em_x11_fork_accept_indirect_worker_result(),
         em_x11_fork_accept_indirect_reaped(),
         em_x11_fork_accept_indirect_code(),
         em_x11_fork_accept_indirect_parent(),
         em_x11_fork_accept_indirect_bytes(),
         em_x11_fork_accept_indirect_wanted());
  printf("accept indirect text %s", em_x11_fork_accept_indirect_text());
  return 0;
}
