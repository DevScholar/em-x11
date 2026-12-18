/*
 * fork -- the process entry points of the em-x11 microkernel.
 *
 * A program that is built through the fork pass links the kernel from
 * native/em_x11/fork_kernel.c into its own module, so these are plain C
 * declarations. The pass turns a function that reaches one of them into a
 * frame and rewrites the call into a suspend, which means a call only works
 * inside a function the pass transformed. That covers every caller that is
 * reachable from the root frame and every function that calls fork, waitpid
 * or a suspend marker directly.
 *
 * The root frame is created from the `.coro` entry the pass emits for the
 * function that was compiled as the root. Its name is the source function
 * name with the `.coro` suffix, declared with an asm label the way
 * examples/fork-hello/fork_program.c does.
 */

#ifndef EM_X11_FORK_H
#define EM_X11_FORK_H

#ifdef __cplusplus
extern "C" {
#endif

/* Fork the current process. The parent gets the child pid, the child gets
 * zero. Both copies continue from the same call. */
int microkernel_fork(void);

/* Wait for a child. The arguments follow waitpid, so a pid of minus one waits
 * for any child and WNOHANG returns zero when no child has ended. The pass
 * rewrites the call into a wait request and stores the status through the
 * pointer after the child reports. */
int microkernel_waitpid(int pid, int *status, int options);

/* Run the scheduler over a root frame until every process has ended. The
 * return value is the exit code of the root process. */
int microkernel_run(void *root);

/* End the process that owns the given pid. The pid comes from the root frame
 * or from microkernel_fork, and the code is the exit code the parent reads. */
int microkernel_exit(int pid);

/* The pid of the process that is running now. */
int microkernel_getpid(void);

/* The word the root frame returned, widened to 64 bits so a double or a 64
 * bit integer return arrives intact. */
long long microkernel_root_result_word(void);

/* The size of the per process arena that images copy, and its cap. A fork
 * past the cap reports ENOMEM instead of starting a child. */
int microkernel_arena_bytes(void);
int microkernel_arena_limit(void);

#ifdef __cplusplus
}
#endif

#endif /* EM_X11_FORK_H */
