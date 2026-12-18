// What a linker level memory cap does to the shared break.
//
// Every process shares one break, and the kernel copies the arena from
// __heap_base to that break for each process. The copy stops at 1 MiB, so a
// process that allocates after a fork pushes the break past the stride and the
// next fork is refused. This probe asks whether a linker level cap can bound one
// process instead of the whole instance. The parent forks once, both processes
// allocate 64 KiB blocks until malloc fails, the child reports its numbers
// through a pipe, and the parent then forks again to see whether the stride or
// the cap refused it.

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

extern void forkable_kernel_init(void);
extern int forkable_kernel_run(void *root);
extern int forkable_kernel_arena_limit(void);
extern int forkable_kernel_arena_bytes(void);
extern void *bound_main_coro(int initial) __asm__("bound_main.coro");

extern unsigned char __heap_base;

#define BOUND_STEP (64 * 1024)
#define BOUND_CEILING (32 * 1024 * 1024)

static int bound_fds[2];
static int bound_forks;
static int bound_child_bytes;
static int bound_child_brk;
static int bound_parent_bytes;
static int bound_parent_brk;
static int bound_second_fork;
static int bound_second_errno;
static int bound_static_end;

static int grow_until_null(void) {
  int total = 0;
  while (total < BOUND_CEILING) {
    unsigned char *block = malloc(BOUND_STEP);
    if (block == 0) {
      break;
    }
    block[0] = 1;
    total += BOUND_STEP;
  }
  return total;
}

static int break_offset(void) {
  return (int)((unsigned char *)sbrk(0) - (unsigned char *)&__heap_base);
}

int bound_main(int initial) {
  bound_static_end = (int)((unsigned char *)&__heap_base - (unsigned char *)0);
  if (pipe(bound_fds) != 0) {
    return 1;
  }
  bound_forks = 1;
  int pid = fork();
  if (pid == 0) {
    if (bound_forks > 1) {
      return 0;
    }
    int bytes = grow_until_null();
    int report[2];
    report[0] = bytes;
    report[1] = break_offset();
    write(bound_fds[1], report, (int)sizeof(report));
    close(bound_fds[1]);
    return 0;
  }
  if (pid < 0) {
    return 2;
  }
  close(bound_fds[1]);
  bound_parent_bytes = grow_until_null();
  int report[2] = {0, 0};
  read(bound_fds[0], report, (int)sizeof(report));
  close(bound_fds[0]);
  int status = 0;
  waitpid(pid, &status, 0);
  bound_child_bytes = report[0];
  bound_child_brk = report[1];
  bound_parent_brk = break_offset();
  bound_forks = 2;
  errno = 0;
  int second = fork();
  bound_second_fork = second;
  bound_second_errno = errno;
  if (second > 0) {
    waitpid(second, &status, 0);
  }
  return 0;
}

int em_x11_fork_bound_start(void) {
  forkable_kernel_init();
  void *root = bound_main_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_fork_bound_static_end(void) { return bound_static_end; }
int em_x11_fork_bound_child_bytes(void) { return bound_child_bytes; }
int em_x11_fork_bound_child_brk(void) { return bound_child_brk; }
int em_x11_fork_bound_parent_bytes(void) { return bound_parent_bytes; }
int em_x11_fork_bound_parent_brk(void) { return bound_parent_brk; }
int em_x11_fork_bound_second_fork(void) { return bound_second_fork; }
int em_x11_fork_bound_second_errno(void) { return bound_second_errno; }
int em_x11_fork_bound_limit(void) { return forkable_kernel_arena_limit(); }
int em_x11_fork_bound_arena(void) { return forkable_kernel_arena_bytes(); }
