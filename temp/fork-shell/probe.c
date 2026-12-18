// A second middle program, started at the same depth as /bin/filenest. It shows
// that a private name of one middle program is invisible to another. The script
// starts it only after /bin/filenest has created its name, and /bin/filenest
// stays alive until this program has answered, so the name exists during the
// whole check.
//
// The name the script created is visible, because both programs share it as
// their parent. The name the other middle program created is not, because the
// lookup walks this program's ancestors and never a sibling.
//
// The answer byte is a mask. Bit one is the script name, bit two is the missing
// sibling name, bit three is the missing name of the other branch.
#include <fcntl.h>
#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void *prog_probe_coro(int initial) __asm__("prog_probe.coro");

int prog_probe(int initial) {
  int mask = 0;
  int named = open("named", O_RDONLY, 0);
  char pair[2];
  int count = named >= 0 ? read(named, pair, 2) : -1;
  if (named >= 0) {
    close(named);
  }
  if (count == 2 && pair[0] == 'x' && pair[1] == 'y') {
    mask |= 1;
  }
  int middle = open("middle", O_RDONLY, 0);
  if (middle < 0) {
    mask |= 2;
  } else {
    close(middle);
  }
  int leaf = open("leafonly", O_RDONLY, 0);
  if (leaf < 0) {
    mask |= 4;
  } else {
    close(leaf);
  }
  write(1, &mask, 1);
  return mask == 7 ? 0 : 1;
}

int em_x11_program_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_probe_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_program_status(void) { return forkable_kernel_run_status(); }
