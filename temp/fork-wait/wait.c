// waitpid and exit status reaping across forked processes.
//
// Three orders. In the first the parent waits while the child is still alive,
// so the parent blocks and the child's exit wakes it. In the second the child
// exits first and the parent reaps a zombie without blocking. In the third the
// parent waits for two children in reverse order of their exit.

extern int microkernel_fork(void);
extern int microkernel_waitpid(int pid, int* status, int options);
extern int microkernel_run(void *root);
extern int microkernel_exit(int pid);
extern void forkable_suspend(void);
extern void *order_wait_first_coro(int initial) __asm__("order_wait_first.coro");
extern void *order_child_first_coro(int initial) __asm__("order_child_first.coro");
extern void *order_two_children_coro(int initial) __asm__("order_two_children.coro");
extern void *parallel_parents_coro(int initial) __asm__("parallel_parents.coro");
extern void *nohang_then_block_coro(int initial) __asm__("nohang_then_block.coro");
extern void *slot_reuse_coro(int initial) __asm__("slot_reuse.coro");

// The child parks three times, so the parent reaches waitpid while the child is
// still running and has to block.
int order_wait_first(int initial) {
  int pid = microkernel_fork();
  if (pid == 0) {
    for (int step = 0; step < 3; step++) {
      forkable_suspend();
    }
    return 5;
  }
  int status = -1;
  int reaped = microkernel_waitpid(pid, &status, 0);
  return reaped * 10 + ((status >> 8) & 0xff) + initial;
}

// The child returns at once, so the parent finds a zombie on its first try.
int order_child_first(int initial) {
  int pid = microkernel_fork();
  if (pid == 0) {
    return 6;
  }
  int status = -1;
  int reaped = microkernel_waitpid(pid, &status, 0);
  return reaped * 10 + ((status >> 8) & 0xff) + initial;
}

// Two children. The parent waits for the second first, which blocks, then for
// the first, which is already reaped and waiting in its slot.
int order_two_children(int initial) {
  int first = microkernel_fork();
  if (first == 0) {
    return 7;
  }
  int second = microkernel_fork();
  if (second == 0) {
    for (int step = 0; step < 2; step++) {
      forkable_suspend();
    }
    return 9;
  }
  int second_status = -1;
  int second_reaped = microkernel_waitpid(second, &second_status, 0);
  int first_status = -1;
  int first_reaped = microkernel_waitpid(first, &first_status, 0);

  int score = ((first_status >> 8) & 0xff) + ((second_status >> 8) & 0xff) * 10;
  if (first_reaped == first && second_reaped == second) {
    score += 100;
  }
  return score + initial;
}

// Two parents wait at the same time. Each grandchild parks, so both children
// block in waitpid before either grandchild exits.
int parallel_parents(int initial) {
  int first = microkernel_fork();
  if (first == 0) {
    int grandchild = microkernel_fork();
    if (grandchild == 0) {
      for (int step = 0; step < 3; step++) {
        forkable_suspend();
      }
      return 4;
    }
    int status = -1;
    int reaped = microkernel_waitpid(grandchild, &status, 0);
    return (reaped == grandchild ? 100 : 0) + ((status >> 8) & 0xff);
  }

  int second = microkernel_fork();
  if (second == 0) {
    int grandchild = microkernel_fork();
    if (grandchild == 0) {
      for (int step = 0; step < 3; step++) {
        forkable_suspend();
      }
      return 5;
    }
    int status = -1;
    int reaped = microkernel_waitpid(grandchild, &status, 0);
    return (reaped == grandchild ? 100 : 0) + ((status >> 8) & 0xff);
  }

  int first_status = -1;
  int first_reaped = microkernel_waitpid(first, &first_status, 0);
  int second_status = -1;
  int second_reaped = microkernel_waitpid(second, &second_status, 0);

  int score = ((first_status >> 8) & 0xff) + ((second_status >> 8) & 0xff) * 10;
  if (first_reaped == first && second_reaped == second) {
    score += 100;
  }
  return score + initial;
}

// A poll first, which has to report zero while the child is still parked, then
// a blocking wait on the same pid.
int nohang_then_block(int initial) {
  int pid = microkernel_fork();
  if (pid == 0) {
    for (int step = 0; step < 3; step++) {
      forkable_suspend();
    }
    return 6;
  }
  int status = -1;
  int polled = microkernel_waitpid(pid, &status, 1);
  int reaped = microkernel_waitpid(pid, &status, 0);
  return (polled == 0 ? 100 : 0) + reaped * 10 + ((status >> 8) & 0xff) + initial;
}

// A reaped slot goes back to the free list, and the next fork reuses it under a
// new pid while the old pid stays unreachable.
int slot_reuse(int initial) {
  int first = microkernel_fork();
  if (first == 0) {
    return 8;
  }
  int first_status = -1;
  int first_reaped = microkernel_waitpid(first, &first_status, 0);

  int second = microkernel_fork();
  if (second == 0) {
    return 9;
  }
  int second_status = -1;
  int second_reaped = microkernel_waitpid(second, &second_status, 0);
  int gone = microkernel_exit(first);

  int score = ((first_status >> 8) & 0xff) + ((second_status >> 8) & 0xff) * 10;
  if (first_reaped == first && second_reaped == second) {
    score += 100;
  }
  if (gone == -1) {
    score += 1000;
  }
  return score + initial;
}

int em_x11_wait_wait_first(void) {
  void *root = order_wait_first_coro(0);
  return microkernel_run(root);
}

int em_x11_wait_child_first(void) {
  void *root = order_child_first_coro(0);
  return microkernel_run(root);
}

int em_x11_wait_two_children(void) {
  void *root = order_two_children_coro(0);
  return microkernel_run(root);
}

int em_x11_wait_parallel_parents(void) {
  void *root = parallel_parents_coro(0);
  return microkernel_run(root);
}

int em_x11_wait_nohang(void) {
  void *root = nohang_then_block_coro(0);
  return microkernel_run(root);
}

int em_x11_wait_slot_reuse(void) {
  void *root = slot_reuse_coro(0);
  return microkernel_run(root);
}
