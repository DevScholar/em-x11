// The middle program of the nested file line. It inherits the file descriptor
// the script opened and the output descriptor the script relayed, and it execs
// the leaf, which uses both. To this instance the file is a host handle, and the
// export hands the same handle to the leaf, so the bytes stay in the script.
//
// It also creates a private name of its own. The name goes into this instance
// table, because no ancestor has it, so the leaf can find it but a program at
// this depth that the script started some other way cannot. The script waits for
// the name to exist before it starts that other program, and this program waits
// on the gate the script gave it until the check has answered, so the name is
// there for the whole check.
//
// Before the fork it renames a file of its own. The old name leaves the table,
// the descriptor keeps the two bytes alive, and the new name carries two other
// bytes, so the leaf and the deep program below it see a name that changed in
// the middle of the chain while a descriptor still reaches the old bytes.
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void *prog_filenest_coro(int initial) __asm__("prog_filenest.coro");

static char leaf_path[] = "/bin/fileleaf";
static char *leaf_arguments[] = {"fileleaf", 0};
static char *leaf_environment[] = {0};

int prog_filenest(int initial) {
  int middle = open("middle", O_CREAT | O_RDWR | O_TRUNC, 0);
  if (middle < 0) {
    return 1;
  }
  if (write(middle, "m", 1) != 1) {
    return 1;
  }
  close(middle);
  // The script waits for this byte before it starts the other middle program,
  // so the private name exists before the check runs.
  if (write(1, "m", 1) != 1) {
    return 1;
  }
  // The rename the programs below this one see. The descriptor stays open, so
  // the bytes written under the old name are still there after the name is gone.
  int shift = open("shift", O_CREAT | O_RDWR | O_TRUNC, 0);
  if (shift < 0) {
    return 1;
  }
  if (write(shift, "AB", 2) != 2 || lseek(shift, 0, SEEK_SET) != 0) {
    return 1;
  }
  if (unlink("shift") != 0) {
    return 1;
  }
  int shifted = open("shifted", O_CREAT | O_RDWR | O_TRUNC, 0);
  if (shifted < 0) {
    return 1;
  }
  if (write(shifted, "CD", 2) != 2) {
    return 1;
  }
  close(shifted);
  int child = fork();
  if (child == 0) {
    // A fixed number above the pipe descriptors the line uses, so the programs
    // below reach the renamed file without an argument to parse.
    dup2(shift, 11);
    execve(leaf_path, leaf_arguments, leaf_environment);
    return 127;
  }
  if (child < 0) {
    return 1;
  }
  int status = 0;
  waitpid(child, &status, 0);
  // The gate holds this instance alive until the other middle program has
  // looked for the private name and answered.
  char gate = 0;
  if (read(0, &gate, 1) != 1) {
    return 1;
  }
  return (status >> 8) & 0xff;
}

int em_x11_program_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_filenest_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_program_status(void) { return forkable_kernel_run_status(); }
