// The third instance of the nested file line. Descriptor 10 is a host handle for
// a file whose bytes live two instances up, so every read and write is a host
// request and the file size it seeks with is the size the descriptor carried
// when it was exported. It appends one byte and reads the three bytes back.
//
// It then works on names instead of a descriptor. A name is looked up in this
// program's table first and then in the tables of its ancestors, so it can open
// the name the script created and the name the middle program created. A name
// nobody has and the flags allow creating goes into this program's own table,
// which makes it invisible to the script and to any program that is not below
// this one in the chain.
//
// The byte it reports is a mask. Bit one is the descriptor work, bit two is the
// name work, and the script reads it back through its own pipe. It then starts
// the fourth instance, which carries the same two descriptors one layer further
// down and reports the rename the middle program made.
#include <fcntl.h>
#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void *prog_fileleaf_coro(int initial) __asm__("prog_fileleaf.coro");

static int report(int good) {
  write(1, &good, 1);
  return good == 0 ? 1 : 0;
}

static int check_descriptor(void) {
  if (lseek(10, 0, SEEK_END) != 2) {
    return 0;
  }
  if (write(10, "C", 1) != 1) {
    return 0;
  }
  if (lseek(10, 0, SEEK_SET) != 0) {
    return 0;
  }
  char buffer[3];
  int count = read(10, buffer, 3);
  if (count != 3 || buffer[0] != 'A' || buffer[1] != 'B' || buffer[2] != 'C') {
    return 0;
  }
  return 1;
}

static int check_names(void) {
  int named = open("named", O_RDONLY, 0);
  if (named < 0) {
    return 0;
  }
  char pair[2];
  int count = read(named, pair, 2);
  close(named);
  if (count != 2 || pair[0] != 'x' || pair[1] != 'y') {
    return 0;
  }
  // The name the middle program created is in its table, which is an ancestor
  // of this instance, so the lookup reaches it.
  int middle = open("middle", O_RDONLY, 0);
  if (middle < 0) {
    return 0;
  }
  char mark = 0;
  count = read(middle, &mark, 1);
  close(middle);
  if (count != 1 || mark != 'm') {
    return 0;
  }
  // This name is not in any ancestor, so it lands in this instance table and
  // the programs above never see it.
  int leafonly = open("leafonly", O_CREAT | O_RDWR | O_TRUNC, 0);
  if (leafonly < 0) {
    return 0;
  }
  if (write(leafonly, "z", 1) != 1) {
    return 0;
  }
  if (lseek(leafonly, 0, SEEK_SET) != 0) {
    return 0;
  }
  char back = 0;
  count = read(leafonly, &back, 1);
  if (count != 1 || back != 'z') {
    return 0;
  }
  // The name is in this table, so the unlink happens here and no ancestor is
  // touched. The descriptor still holds the bytes until it closes.
  if (unlink("leafonly") != 0) {
    return 0;
  }
  close(leafonly);
  if (open("leafonly", O_RDONLY, 0) >= 0) {
    return 0;
  }
  return 1;
}

int prog_fileleaf(int initial) {
  int mask = 0;
  if (check_descriptor()) {
    mask |= 1;
  }
  if (check_names()) {
    mask |= 2;
  }
  report(mask);
  if (mask != 3) {
    return 1;
  }
  // The fourth instance. The descriptor this program holds crosses the exec as a
  // relay and as a host handle, so the deep program asks the host for the same
  // file bytes one layer further down. The exit code of this program is the code
  // the deep program returns, so the layer above reads the mask the same way.
  char *arguments[] = {"deep", 0};
  execve("/bin/deep", arguments, 0);
  return 127;
}

int em_x11_program_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_fileleaf_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_program_status(void) { return forkable_kernel_run_status(); }
