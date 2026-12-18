// The fourth instance of the nested file line. The middle program opened a file
// under a name, wrote two bytes, removed the name and created another one with
// different bytes, so this program is the first one below the change. It reads
// the descriptor the middle program kept open and checks that the bytes are the
// ones written before the name changed, that the old name is gone from the
// chain, and that the new name still resolves two layers up.
//
// It then opens the names its ancestors created and creates a name of its own.
// The lookup walks the three tables above it, while a name nobody has lands in
// this instance table and never reaches the layers above.
//
// The answer is two writes on the descriptor the leaf inherited, which is a relay
// of a relay of the pipe the script holds. The first write is the chain mask, the
// second is a block larger than one pipe, so the host hands it over in more than
// one call. The write through the file handle goes the other way, from this
// instance into the slot the script opened.
//
// Descriptor 12 is a pipe the script opened, filled and passed down two execs
// without touching it again. A child process of this one writes a block into it,
// finds no room and parks on the relay wait queue until the script drains it.
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void *prog_deep_coro(int initial) __asm__("prog_deep.coro");

// Descriptor 11 is a host handle for the file the middle program renamed. The
// bytes live in the middle instance, and the name is already gone there, so this
// read only works because the descriptor keeps the slot alive.
static int check_renamed_descriptor(void) {
  if (lseek(11, 0, SEEK_SET) != 0) {
    return 0;
  }
  char pair[2];
  int count = read(11, pair, 2);
  if (count != 2 || pair[0] != 'A' || pair[1] != 'B') {
    return 0;
  }
  return 1;
}

// The middle program removed the old name and created a new one, so a lookup
// from two layers down must miss the old name and find the new one.
static int check_renamed_name(void) {
  int stale = open("shift", O_RDONLY, 0);
  if (stale >= 0) {
    close(stale);
    return 0;
  }
  int shifted = open("shifted", O_RDONLY, 0);
  if (shifted < 0) {
    return 0;
  }
  char pair[2];
  int count = read(shifted, pair, 2);
  close(shifted);
  if (count != 2 || pair[0] != 'C' || pair[1] != 'D') {
    return 0;
  }
  return 1;
}

// The rename in the middle layer leaves the names above and below it alone. The
// script name is three layers up, the middle name is two layers up.
static int check_ancestor_names(void) {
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
  return 1;
}

// This name is in no ancestor, so it lands in the table of this instance. The
// unlink finds it here as well, and the bytes survive until the last close.
static int check_own_name(void) {
  int own = open("deeponly", O_CREAT | O_RDWR | O_TRUNC, 0);
  if (own < 0) {
    return 0;
  }
  if (write(own, "w", 1) != 1) {
    close(own);
    return 0;
  }
  if (lseek(own, 0, SEEK_SET) != 0) {
    close(own);
    return 0;
  }
  char back = 0;
  int count = read(own, &back, 1);
  if (count != 1 || back != 'w') {
    close(own);
    return 0;
  }
  if (unlink("deeponly") != 0) {
    close(own);
    return 0;
  }
  close(own);
  int reopened = open("deeponly", O_RDONLY, 0);
  if (reopened >= 0) {
    close(reopened);
    return 0;
  }
  return 1;
}

// The descriptor the script opened two layers up is a host handle here, and a
// write through it has to reach the slot the script owns. The script reads the
// byte back through its own descriptor, so the length of that read is the test.
static int check_remote_write(void) {
  if (lseek(10, 0, SEEK_END) != 3) {
    return 0;
  }
  if (write(10, "Z", 1) != 1) {
    return 0;
  }
  return 1;
}

int prog_deep(int initial) {
  unsigned char chain_mask = 0;
  if (check_renamed_descriptor()) {
    chain_mask |= 1;
  }
  if (check_renamed_name()) {
    chain_mask |= 2;
  }
  if (check_ancestor_names()) {
    chain_mask |= 4;
  }
  if (check_remote_write()) {
    chain_mask |= 8;
  }
  unsigned char own_mask = check_own_name() ? 8 : 0;
  // A child process takes the spare write, so the park is attempted before the
  // report is complete. The child writes one byte to the gate and then the block,
  // and the parent waits for that byte before it reports, so the block write
  // always meets the pipe the script filled. Without the gate the parent reaches
  // the end of its report first, the script drains, and the write never parks.
  int gate[2];
  if (pipe(gate) != 0) {
    return 1;
  }
  int spare_child = fork();
  if (spare_child == 0) {
    close(gate[0]);
    char mark = 'g';
    if (write(gate[1], &mark, 1) != 1) {
      return 1;
    }
    char fill[128];
    for (int index = 0; index < 128; index++) {
      fill[index] = 'W';
    }
    if (write(12, fill, 128) != 128) {
      return 1;
    }
    return 1;
  }
  if (spare_child < 0) {
    return 1;
  }
  close(gate[1]);
  char gate_byte = 0;
  if (read(gate[0], &gate_byte, 1) != 1) {
    return 1;
  }
  close(gate[0]);
  if (write(1, &chain_mask, 1) != 1) {
    return 1;
  }
  // The second report is larger than one pipe, so the host hands it over in more
  // than one call and the request stays open between them. The first byte of the
  // block is the own name mask.
  char block[200];
  for (int index = 1; index < 200; index++) {
    block[index] = 'F';
  }
  block[0] = (char)own_mask;
  if (write(1, block, 200) != 200) {
    return 1;
  }
  // The spare write is parked by now. The report reaches the script, the script
  // drains the pipe, and the host wakes the child, so this wait returns only
  // after the relay wait queue did its work.
  int spare_status = 0;
  waitpid(spare_child, &spare_status, 0);
  // The exit code carries the same mask, so the host can report the fourth
  // instance without reading the pipe.
  return chain_mask | own_mask;
}

int em_x11_program_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_deep_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_program_status(void) { return forkable_kernel_run_status(); }
