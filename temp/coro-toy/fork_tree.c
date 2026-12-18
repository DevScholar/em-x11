extern int forkable_fork(void);
extern void forkable_suspend(void);
extern int forkable_kernel_run(void *root);
extern int forkable_kernel_exit(int pid);
extern int forkable_kernel_max_depth(int pid);
extern void *process_main_coro(int initial) __asm__("process_main.coro");

// A three frame tree with the fork in the deepest frame. Every call site is a
// suspend point, so the kernel schedules main, middle and leaf as three
// separate stack entries and the fork is visible to the kernel.
static int tree_counter = 0;

static int leaf(int value) {
  forkable_suspend();
  int pid = forkable_fork();
  if (pid == 0) {
    tree_counter += 2;
    return value + 2 + tree_counter;
  }
  tree_counter += 1;
  return value + 1 + tree_counter;
}

static int middle(int value) {
  forkable_suspend();
  return leaf(value) + 10;
}

int process_main(int initial) {
  tree_counter = initial;
  return middle(initial) + 100;
}

int forkable_run(int initial) {
  void *root = process_main_coro(initial);
  return forkable_kernel_run(root);
}
