// The program that runs in the second instance.
//
// It puts the relayed descriptor into nonblocking mode and reads five times. An
// empty pipe returns minus one with EAGAIN and never parks, a partial answer
// returns the count that landed instead of asking again, the two good reads
// carry the two parts of the word, and the last one has no data at all.
//
// A fifth read gets nothing at all, an end of stream, and returns zero.
//
// The exit code packs the five outcomes as 16 + 8 + 4 + 2 + 1 = 31.

#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void forkable_suspend(void);
extern void *prog_nb_child_coro(int initial) __asm__("prog_nb_child.coro");

#define REQUEST_SIZE 5

int prog_nb_child(int initial) {
  forkable_suspend();
  if (fcntl(0, F_SETFL, O_NONBLOCK) != 0) {
    return 70;
  }
  char buffer[REQUEST_SIZE];
  int score = 0;
  errno = 0;
  int first = read(0, buffer, REQUEST_SIZE);
  if (first == -1 && errno == EAGAIN) {
    score += 8;
  }
  int second = read(0, buffer, REQUEST_SIZE);
  if (second == 2 && buffer[0] == 'h' && buffer[1] == 'e') {
    score += 4;
  }
  errno = 0;
  int third = read(0, buffer, REQUEST_SIZE);
  if (third == -1 && errno == EAGAIN) {
    score += 2;
  }
  int fourth = read(0, buffer, REQUEST_SIZE);
  if (fourth == 3 && buffer[0] == 'l' && buffer[1] == 'l' && buffer[2] == 'o') {
    score += 1;
  }
  errno = 0;
  int fifth = read(0, buffer, REQUEST_SIZE);
  if (fifth == 0) {
    score += 16;
  }
  return score;
}

int em_x11_child_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_nb_child_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_child_status(void) { return forkable_kernel_run_status(); }
