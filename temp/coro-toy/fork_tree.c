extern int hwjs_fork(void);
extern void hwjs_suspend(void);
extern int hwjs_kernel_run(void *root);
extern int hwjs_kernel_exit(int pid);
extern int hwjs_kernel_max_depth(int pid);
extern void *process_main_coro(int initial) __asm__("process_main.coro");

// A three frame tree with the fork in the deepest frame. Every call site is a
// suspend point, so the kernel schedules main, middle and leaf as three
// separate stack entries and the fork is visible to the kernel.
static int tree_counter = 0;

static int leaf(int value) {
  hwjs_suspend();
  int pid = hwjs_fork();
  if (pid == 0) {
    tree_counter += 2;
    return value + 2 + tree_counter;
  }
  tree_counter += 1;
  return value + 1 + tree_counter;
}

static int middle(int value) {
  hwjs_suspend();
  return leaf(value) + 10;
}

int process_main(int initial) {
  tree_counter = initial;
  return middle(initial) + 100;
}

int hwjs_run(int initial) {
  void *root = process_main_coro(initial);
  return hwjs_kernel_run(root);
}
