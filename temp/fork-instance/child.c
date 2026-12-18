// The program that runs in the second instance.
//
// Its start state comes from the block the host writes before the kernel starts
// it, so the program reads its own path, arguments and environment from this
// instance instead of inheriting anything from the parent. The module is built
// with the same kernel and the same pass, and the suspend marker exercises the
// frame path here too.

extern int microkernel_run(void *root);
extern int microkernel_parse_arguments(int size);
extern void forkable_suspend(void);
extern void *prog_b_coro(int initial) __asm__("prog_b.coro");
extern const char *microkernel_start_path;
extern int microkernel_start_argc;
extern char **microkernel_start_argv;
extern int microkernel_start_envc;
extern char **microkernel_start_envp;

static int string_length(const char *text) {
  int length = 0;
  while (text[length] != 0) {
    length++;
  }
  return length;
}

int prog_b(int initial) {
  forkable_suspend();
  int score = string_length(microkernel_start_path);
  for (int index = 0; index < microkernel_start_argc; index++) {
    score += string_length(microkernel_start_argv[index]);
  }
  for (int index = 0; index < microkernel_start_envc; index++) {
    score += string_length(microkernel_start_envp[index]);
  }
  return 200 + score + initial;
}

int em_x11_child_main(int argument_bytes) {
  if (microkernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_b_coro(0);
  return microkernel_run(root);
}
