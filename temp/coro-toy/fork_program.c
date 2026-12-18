extern int microkernel_fork(void);
extern void forkable_suspend(void);
extern void *microkernel_alloc(int size);
extern int microkernel_run(void *root);
extern int microkernel_exit(int pid);
extern int microkernel_frames(int pid);
extern int microkernel_walk(int pid);

extern void *process_main_coro(int initial) __asm__("process_main.coro");

// A plain C global. Nothing in this file marks it as per process. The pass
// lists every mutable global in microkernel_state_private_regions, and the kernel copies
// those bytes with the rest of the image, so each process gets its own value.
static int process_counter = 5;

// One ordinary suspend point, so the fork happens inside a frame tree with a
// child frame already registered.
static int prepare(int value) {
  int next = value + 1;
  forkable_suspend();
  return next;
}

int process_main(int initial) {
  process_counter = initial;
  int *value = (int *)microkernel_alloc(4);
  *value = prepare(initial);

  int pid = microkernel_fork();
  if (pid == 0) {
    process_counter += 2;
    *value = *value + 2;
    int grandchild = microkernel_fork();
    if (grandchild == 0) {
      process_counter += 3;
      *value = *value + 3;
      return *value + process_counter;
    }
    return *value + process_counter;
  }

  process_counter += 1;
  *value = *value + 1;
  return *value + process_counter;
}

int microkernel_state_run(int initial) {
  void *root = process_main_coro(initial);
  return microkernel_run(root);
}
