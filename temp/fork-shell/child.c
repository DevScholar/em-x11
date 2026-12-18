// The program the shell hands the instance to. No suspend marker appears here,
// the pass finds every suspend point from the libc calls alone.
//
// The script has eight lines.
//   /bin/shout | upper | /bin/suffix   two programs from the path table around
//                                      one builtin, joined by two pipes
//   hello | /bin/upper | suffix        one builtin, one program, one builtin
//   flood | /bin/drain                 a builtin that writes more than one pipe
//                                      can hold, and a program that reads it
//   /bin/big x2 | /bin/sink            two programs that write 400 bytes into a
//                                      pipe that holds 128, and a program that
//                                      drains it after both writes parked
//   /bin/spawn                         a program that forks and execs
//                                      /bin/inner in a third instance; both
//                                      write on the descriptor this instance
//                                      gave the outer one
//   /bin/filenest                      a program that execs /bin/fileleaf,
//                                      both holding the file descriptor this
//                                      line opened, and the leaf opens and
//                                      removes names in this instance table
//   /bin/hold x8                       eight stages at once, so the process
//                                      table fills at seven and the eighth fork
//                                      is refused
//   hello > captured ; upper < captured > uppercased
//                                      two builtins with their descriptors on
//                                      named files
//
// A stage carries a name. A name in the path table starts a program, a name in
// the builtin table runs in the forked child. The first two lines hold three
// program stages and three builtin stages between them.
//
// The programs run in another instance, but this instance is not parked for
// good. When a program asks for bytes its input pipe does not have yet, the host
// runs this instance so the stage that writes them can make progress. That is
// what lets a builtin stage and the program stage after it overlap. The kernel
// carries eight exec slots, but the process table holds eight entries counting
// this one, so seven stages can be out at the same time.
//
// The file probe opens the same descriptor again, seeks to its end, writes one
// byte, seeks back and reads the three bytes. It then unlinks the name while
// that descriptor is open, fills the table so a freed slot would be visible,
// checks that a new name does not get the slot yet, reads the bytes back through
// the open descriptor, and only after the close does a new open succeed.
//
// The nested line shows the relay chain. The inner program writes on the
// descriptor its parent program inherited, which is a relay of this instance's
// pipe, and the parent program writes one more byte after it waits, so the two
// bytes arrive in the order the two instances produced them.
//
// The nested file line shows the other chain. The leaf gets the descriptor as a
// host handle, appends a byte to the file this instance opened, and reads the
// three bytes back through the same handle. This instance then reads the same
// three bytes through its own descriptor, which proves both that the write
// reached the slot and that the nested reference was released when the nested
// program finished, because the unlink after the last close frees the slot.
//
// The names in that line show the scopes. The middle program creates a name of
// its own, the leaf one level down opens it, and a second program at the middle
// depth that this instance starts cannot see it, because a lookup walks
// ancestors and never a sibling. The name the leaf creates is private to the
// leaf, so neither the middle program nor this instance sees it. The middle
// program stays alive on a gate until the check has answered, so the name exists
// for the whole check.
//
// The fourth instance carries the chain one layer further. The middle program
// renames a file of its own before the fork, so its old name is gone, its new
// name is there, and the descriptor it kept open still reaches the two bytes
// written under the old name. The leaf starts the deep program, which reads that
// descriptor through the host handle it inherited, opens the script name three
// layers up and the middle name two layers up, creates a private name of its
// own, and writes its answer twice on the descriptor chain.
//
// The script returns a packed score. The billions digit is the nested name work,
// the hundred-millions digit is the relay write queue, the ten-millions digit is
// the nested file line with the fourth instance below it, the millions digit is
// the process table limit, the hundred-thousands digit is the nested exec, the
// ten-thousands digit is the overlapping line, the thousands digit is the poll
// result, the hundreds digit is the first line, the tens digit is the second
// line, and the ones digit is the redirected line, the file probe and the
// lookup of a command that does not exist.

#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern int forkable_kernel_run(void *root);
extern int forkable_kernel_run_status(void);
extern int forkable_kernel_parse_arguments(int size);
extern void *prog_child_coro(int initial) __asm__("prog_child.coro");

// The number a child reports back to the top level, so the one for a command
// that does not exist has a value of its own.
enum {
  builtin_hello = 1,
  builtin_upper = 2,
  builtin_suffix = 3,
  builtin_missing = 4,
  builtin_flood = 5,
};

// The path table maps a command name to the program the host starts for it. A
// name that is not in this table is looked up in the builtin table instead.
typedef struct {
  const char *name;
  const char *path;
} program_entry_t;

static const program_entry_t program_table[] = {
    {"/bin/shout", "/bin/shout"},
    {"/bin/upper", "/bin/upper"},
    {"/bin/suffix", "/bin/suffix"},
    {"/bin/drain", "/bin/drain"},
    {"/bin/hold", "/bin/hold"},
    {"/bin/spawn", "/bin/spawn"},
    {"/bin/big", "/bin/big"},
    {"/bin/sink", "/bin/sink"},
    {"/bin/probe", "/bin/probe"},
};

// The script holds one entry per stage. The first line and the second line are
// both three stages long, the third line is the overlapping pair, and the
// redirected line names the files it uses.
static const char *const pipeline_program[] = {"/bin/shout", "upper",
                                               "/bin/suffix"};
static const char *const pipeline_builtin[] = {"hello", "/bin/upper", "suffix"};
static const char *const overlap_line[] = {"flood", "/bin/drain"};
static const char *const queue_line[] = {"/bin/big", "/bin/sink"};

typedef struct {
  const char *name;
  const char *input_path;
  const char *output_path;
} redirect_entry_t;

static const redirect_entry_t redirect_line[] = {
    {"hello", 0, "captured"},
    {"upper", "captured", "uppercased"},
};

static int run_hello(void) {
  char word[2] = {'h', 'i'};
  return write(1, word, 2) == 2 ? 0 : 1;
}

static int run_upper(void) {
  char buffer[8];
  int count = read(0, buffer, 8);
  if (count <= 0) {
    return 0;
  }
  for (int index = 0; index < count; index++) {
    if (buffer[index] >= 'a' && buffer[index] <= 'z') {
      buffer[index] = (char)(buffer[index] - 32);
    }
  }
  return write(1, buffer, count) == count ? 0 : 1;
}

// The third stage adds one character, so its output is longer than what the
// first stage wrote and the parent can tell the stages apart.
static int run_suffix(void) {
  char buffer[8];
  int count = read(0, buffer, 7);
  if (count <= 0) {
    return 0;
  }
  buffer[count] = '!';
  return write(1, buffer, count + 1) == count + 1 ? 0 : 1;
}

// Two hundred bytes do not fit the 128 byte pipe. The writer fills the pipe,
// parks, and continues only when the program on the other end drains it, so the
// two stages have to overlap for the line to finish.
static int run_flood(void) {
  char block[25];
  for (int index = 0; index < 25; index++) {
    block[index] = 'a';
  }
  for (int chunk = 0; chunk < 8; chunk++) {
    if (write(1, block, 25) != 25) {
      return 1;
    }
  }
  return 0;
}

static int find_builtin(const char *name) {
  if (strcmp(name, "hello") == 0) {
    return builtin_hello;
  }
  if (strcmp(name, "upper") == 0) {
    return builtin_upper;
  }
  if (strcmp(name, "suffix") == 0) {
    return builtin_suffix;
  }
  if (strcmp(name, "flood") == 0) {
    return builtin_flood;
  }
  return builtin_missing;
}

static const char *find_program_path(const char *name) {
  for (unsigned int index = 0;
       index < sizeof program_table / sizeof program_table[0]; index++) {
    if (strcmp(name, program_table[index].name) == 0) {
      return program_table[index].path;
    }
  }
  return 0;
}

static int run_builtin(int which) {
  if (which == builtin_hello) {
    return run_hello();
  }
  if (which == builtin_upper) {
    return run_upper();
  }
  if (which == builtin_suffix) {
    return run_suffix();
  }
  if (which == builtin_flood) {
    return run_flood();
  }
  return 127;
}

// The child returns minus the builtin it has to run, the parent gets the pid.
// A program from the path table execs instead, so the child leaves this
// instance and the host starts the program in another one.
static int start_stage(const char *name, int input, int output) {
  const char *path = find_program_path(name);
  int which = find_builtin(name);
  int child = fork();
  if (child != 0) {
    return child;
  }
  if (input >= 0) {
    dup2(input, 0);
  }
  if (output >= 0) {
    dup2(output, 1);
  }
  if (path != 0) {
    char *arguments[] = {(char *)name, 0};
    execve((char *)path, arguments, 0);
    return 127;
  }
  return -which;
}

// The kernel carries eight exec slots, so the three stages of a line all start
// before the first one answers. Both program stages of the first line are out
// at the same time, and the host answers each request by its slot.
static int run_pipeline(const char *const *line, int *ready_out, int *ok_out) {
  int feed[2];
  int middle[2];
  int result[2];
  *ready_out = 0;
  *ok_out = 0;
  if (pipe(feed) != 0 || pipe(middle) != 0 || pipe(result) != 0) {
    return 0;
  }
  int first = start_stage(line[0], -1, feed[1]);
  if (first < 0) {
    close(feed[0]);
    close(feed[1]);
    close(middle[0]);
    close(middle[1]);
    close(result[0]);
    close(result[1]);
    return first;
  }
  close(feed[1]);
  int second = start_stage(line[1], feed[0], middle[1]);
  if (second < 0) {
    close(feed[0]);
    close(middle[0]);
    close(middle[1]);
    close(result[0]);
    close(result[1]);
    return second;
  }
  close(middle[1]);
  int third = start_stage(line[2], middle[0], result[1]);
  if (third < 0) {
    close(feed[0]);
    close(middle[0]);
    close(result[0]);
    close(result[1]);
    return third;
  }
  close(middle[0]);
  close(result[1]);
  char output[8];
  int count = 0;
  while (count < 3) {
    int got = read(result[0], output + count, 3 - count);
    if (got <= 0) {
      break;
    }
    count += got;
  }
  close(result[0]);
  // The poll runs after the stages so that the two forks are already made when
  // the host starts a program. The first stage has exited by now, so this read
  // end has no writer left and reports hangup, which is still one event.
  struct pollfd watch;
  watch.fd = feed[0];
  watch.events = POLLIN;
  watch.revents = 0;
  *ready_out = poll(&watch, 1, 100) == 1 ? 1 : 0;
  close(feed[0]);
  int status = 0;
  if (first > 0) {
    waitpid(first, &status, 0);
  }
  if (second > 0) {
    waitpid(second, &status, 0);
  }
  if (third > 0) {
    waitpid(third, &status, 0);
  }
  if (count == 3 && output[0] == 'H' && output[1] == 'I' && output[2] == '!') {
    *ok_out = 1;
  }
  return 0;
}

static int read_named_file(const char *path, char *buffer, int size) {
  int descriptor = open(path, O_RDONLY, 0);
  if (descriptor < 0) {
    return -1;
  }
  int count = read(descriptor, buffer, size);
  close(descriptor);
  return count;
}

// Each command runs in a forked child with its descriptors moved onto a named
// file. The kernel file table is instance wide, so the second child reads what
// the first child wrote.
static int run_redirect_line(const redirect_entry_t *line, int count,
                             int *ok_out) {
  *ok_out = 0;
  int status = 0;
  for (int index = 0; index < count; index++) {
    int which = find_builtin(line[index].name);
    if (which == builtin_missing) {
      return 0;
    }
    int child = fork();
    if (child != 0) {
      if (child < 0) {
        return child;
      }
      waitpid(child, &status, 0);
      if (((status >> 8) & 0xff) != 0) {
        return 0;
      }
      continue;
    }
    if (line[index].input_path != 0) {
      int input = open(line[index].input_path, O_RDONLY, 0);
      if (input < 0) {
        return 127;
      }
      dup2(input, 0);
      close(input);
    }
    if (line[index].output_path != 0) {
      int output =
          open(line[index].output_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
      if (output < 0) {
        return 127;
      }
      dup2(output, 1);
      close(output);
    }
    return -which;
  }
  char buffer[8];
  int captured = read_named_file("captured", buffer, 8);
  if (captured != 2 || buffer[0] != 'h' || buffer[1] != 'i') {
    return 0;
  }
  int uppercased = read_named_file("uppercased", buffer, 8);
  if (uppercased != 2 || buffer[0] != 'H' || buffer[1] != 'I') {
    return 0;
  }
  *ok_out = 1;
  return 0;
}

// Exactly one program stage, started without waiting for the builtin before it.
// The builtin writes 200 bytes into a pipe that holds 128, so the producer
// parks on a full pipe, the program parks on an empty one, and only the host
// running this instance between the two can finish the line.
static int run_overlap_line(const char *const *line, int *ok_out) {
  int feed[2];
  int result[2];
  *ok_out = 0;
  if (pipe(feed) != 0 || pipe(result) != 0) {
    return 0;
  }
  int producer = start_stage(line[0], -1, feed[1]);
  if (producer < 0) {
    close(feed[0]);
    close(feed[1]);
    close(result[0]);
    close(result[1]);
    return producer;
  }
  close(feed[1]);
  int consumer = start_stage(line[1], feed[0], result[1]);
  if (consumer < 0) {
    close(feed[0]);
    close(result[0]);
    close(result[1]);
    return consumer;
  }
  close(feed[0]);
  close(result[1]);
  char output[200];
  int total = 0;
  while (total < 200) {
    int count = read(result[0], output + total, 200 - total);
    if (count <= 0) {
      break;
    }
    total += count;
  }
  close(result[0]);
  int status = 0;
  waitpid(producer, &status, 0);
  waitpid(consumer, &status, 0);
  int ok = total == 200 ? 1 : 0;
  for (int index = 0; index < total && ok; index++) {
    if (output[index] != 'A') {
      ok = 0;
    }
  }
  *ok_out = ok;
  return 0;
}

// Two program stages write more than the pipe holds in one call, and the reader
// is a third program. Both writes park on the full pipe and the host wakes them
// in arrival order as the reader takes bytes, so the line only finishes when the
// relay wait queue and the cross instance wake both work.
static int run_queue_line(const char *const *line, int *ok_out) {
  int feed[2];
  int writers[2];
  *ok_out = 0;
  if (pipe(feed) != 0) {
    return 0;
  }
  for (int index = 0; index < 2; index++) {
    writers[index] = start_stage(line[0], -1, feed[1]);
    if (writers[index] < 0) {
      close(feed[0]);
      close(feed[1]);
      return writers[index];
    }
  }
  close(feed[1]);
  int reader = start_stage(line[1], feed[0], -1);
  if (reader < 0) {
    close(feed[0]);
    return reader;
  }
  close(feed[0]);
  int status = 0;
  int ok = 1;
  for (int index = 0; index < 2; index++) {
    waitpid(writers[index], &status, 0);
    if (((status >> 8) & 0xff) != 0) {
      ok = 0;
    }
  }
  waitpid(reader, &status, 0);
  if (((status >> 8) & 0xff) != 0) {
    ok = 0;
  }
  *ok_out = ok;
  return 0;
}

// A program that starts a program. The stage is `/bin/spawn`, which forks and
// execs `/bin/inner` from inside its own instance, so the nested request takes
// a slot there and the host starts a third instance for it. The inner program
// exits 7, the stage waits for it and writes the digit to its own output.
static int run_nested_line(int *ok_out) {
  int result[2];
  *ok_out = 0;
  if (pipe(result) != 0) {
    return 0;
  }
  int child = start_stage("/bin/spawn", -1, result[1]);
  if (child < 0) {
    close(result[0]);
    close(result[1]);
    return child;
  }
  close(result[1]);
  char output[2];
  int count = 0;
  while (count < 2) {
    int got = read(result[0], output + count, 2 - count);
    if (got <= 0) {
      break;
    }
    count += got;
  }
  close(result[0]);
  int status = 0;
  if (child > 0) {
    waitpid(child, &status, 0);
  }
  // The inner program writes the first byte from the third instance and the
  // program that started it writes the second from the second instance, so both
  // reach the pipe this instance holds through the relay chain.
  if (count == 2 && output[0] == '7' && output[1] == '!' &&
      ((status >> 8) & 0xff) == 0) {
    *ok_out = 1;
  }
  return 0;
}

// A file this instance opens, handed to a program that hands it to a program.
// The descriptor crosses two execs as a host handle, so the third instance
// reads and writes the bytes that live in this instance file table, and the
// bytes it wrote are read back here.
//
// The middle program only waits. The leaf reads the two bytes already in the
// file, appends one more at the end, reads all three back and reports whether
// it saw them. It reports on the descriptor the stage inherited, which is a
// relay of this instance pipe, so the answer crosses the same chain. The leaf
// then starts the fourth instance, which reads the file the middle program
// renamed and opens the names of the three layers above it. Both reports arrive
// on the same descriptor, so the line also proves that a second write from the
// fourth instance reaches the pipe this instance owns.
//
// The same leaf then opens a name this line created and creates one of its own,
// which only works if open and unlink resolve against this instance table. The
// answer is three bytes from the pipe, the leaf mask, the deep chain mask and
// the first byte of the block the deep program writes as its second write,
// followed by the rest of that block.
//
// The line also gives the fourth instance a pipe of its own that nothing else
// touches. The script fills the pipe before the fork, so the write the deep
// program makes finds no room and parks on the relay wait queue. The script
// drains that pipe before it waits for the leaf, which is what lets the parked
// write finish.
static int run_nested_file_line(int *ok_out, int *name_out) {
  *ok_out = 0;
  *name_out = 0;
  int descriptor = open("nested", O_CREAT | O_RDWR | O_TRUNC, 0);
  if (descriptor < 0) {
    return 0;
  }
  if (write(descriptor, "AB", 2) != 2 ||
      lseek(descriptor, 0, SEEK_END) != 2) {
    close(descriptor);
    return 0;
  }
  int named = open("named", O_CREAT | O_RDWR | O_TRUNC, 0);
  if (named < 0) {
    close(descriptor);
    return 0;
  }
  if (write(named, "xy", 2) != 2) {
    close(named);
    close(descriptor);
    return 0;
  }
  close(named);
  int result[2];
  int gate[2];
  int answer[2];
  int spare[2];
  if (pipe(result) != 0) {
    close(descriptor);
    return 0;
  }
  if (pipe(gate) != 0) {
    close(result[0]);
    close(result[1]);
    close(descriptor);
    return 0;
  }
  if (pipe(answer) != 0) {
    close(gate[0]);
    close(gate[1]);
    close(result[0]);
    close(result[1]);
    close(descriptor);
    return 0;
  }
  // The spare pipe is the only one this line never drains early, so a writer
  // three instances down can park on it. The script fills it before the fork,
  // because the host resumes this instance after every relayed write it takes,
  // and an empty pipe would let the writer finish in one call.
  if (pipe(spare) != 0) {
    close(answer[0]);
    close(answer[1]);
    close(gate[0]);
    close(gate[1]);
    close(result[0]);
    close(result[1]);
    close(descriptor);
    return 0;
  }
  char spare_fill[128];
  for (int index = 0; index < 128; index++) {
    spare_fill[index] = 'V';
  }
  if (write(spare[1], spare_fill, 128) != 128) {
    close(spare[0]);
    close(spare[1]);
    close(answer[0]);
    close(answer[1]);
    close(gate[0]);
    close(gate[1]);
    close(result[0]);
    close(result[1]);
    close(descriptor);
    return 0;
  }
  int child = fork();
  if (child != 0) {
    close(result[1]);
    close(gate[0]);
    close(spare[1]);
    if (child < 0) {
      close(result[0]);
      close(answer[0]);
      close(answer[1]);
      close(gate[1]);
      close(descriptor);
      close(spare[0]);
      return 0;
    }
  } else {
    // The leaf reaches the file by a fixed number, which keeps the program free
    // of an argument it would otherwise have to parse. The number is above the
    // pipe descriptors this line uses, so no dup2 below overwrites another end.
    // The spare write end moves first, because the read end of that pipe may
    // hold the number the file descriptor takes below.
    dup2(spare[1], 12);
    close(spare[0]);
    close(spare[1]);
    dup2(descriptor, 10);
    dup2(result[1], 1);
    dup2(gate[0], 0);
    close(result[1]);
    close(gate[0]);
    close(gate[1]);
    close(answer[0]);
    close(answer[1]);
    char *arguments[] = {"filenest", 0};
    execve("/bin/filenest", arguments, 0);
    // The fork child leaves through the top of the program, the same way a
    // stage returns from the line it started.
    return -builtin_missing;
  }
  // The middle program writes one byte once its private name exists, and the
  // script starts the second middle program only after that byte, so the check
  // runs while the name is there.
  char mark = 0;
  int mark_count = 0;
  while (mark_count < 1) {
    int got = read(result[0], &mark + mark_count, 1 - mark_count);
    if (got <= 0) {
      break;
    }
    mark_count += got;
  }
  int probe = start_stage("/bin/probe", -1, answer[1]);
  close(answer[1]);
  if (probe < 0) {
    close(result[0]);
    close(answer[0]);
    close(gate[1]);
    close(descriptor);
    return probe;
  }
  unsigned char probe_mask = 0;
  int probe_count = 0;
  while (probe_count < 1) {
    int got = read(answer[0], (char *)&probe_mask + probe_count, 1 - probe_count);
    if (got <= 0) {
      break;
    }
    probe_count += got;
  }
  close(answer[0]);
  // The check has answered, so the middle program can leave the gate and let
  // its own process finish.
  if (write(gate[1], "g", 1) != 1) {
    close(result[0]);
    close(gate[1]);
    close(descriptor);
    return 0;
  }
  close(gate[1]);
  unsigned char report_bytes[202] = {0};
  int answer_count = 0;
  while (answer_count < 202) {
    int got = read(result[0], (char *)report_bytes + answer_count,
                   202 - answer_count);
    if (got <= 0) {
      break;
    }
    answer_count += got;
  }
  close(result[0]);
  // The deep program writes one block into the spare pipe, which this instance
  // filled before the fork, so that write finds no room and parks. Reading the
  // first block frees the room, the host wakes the parked writer, and its block
  // follows. The byte value tells the two blocks apart.
  char spare_bytes[256];
  int spare_count = 0;
  while (spare_count < 256) {
    int got = read(spare[0], spare_bytes + spare_count, 256 - spare_count);
    if (got <= 0) {
      break;
    }
    spare_count += got;
  }
  close(spare[0]);
  int park_ok = spare_count == 256 ? 1 : 0;
  for (int index = 0; index < 256 && park_ok; index++) {
    unsigned char expected = index < 128 ? 'V' : 'W';
    if ((unsigned char)spare_bytes[index] != expected) {
      park_ok = 0;
    }
  }
  int child_status = 0;
  waitpid(child, &child_status, 0);
  int probe_status = 0;
  waitpid(probe, &probe_status, 0);
  int leaf_ok = answer_count == 202 && report_bytes[0] == 3;
  int deep_ok = answer_count == 202 && report_bytes[1] == 15 &&
                report_bytes[2] == 8 &&
                ((child_status >> 8) & 0xff) == 15;
  int filler_ok = answer_count == 202 ? 1 : 0;
  for (int index = 3; index < 202 && filler_ok; index++) {
    if (report_bytes[index] != 'F') {
      filler_ok = 0;
    }
  }
  int ok = leaf_ok && deep_ok && filler_ok && park_ok &&
           ((probe_status >> 8) & 0xff) == 0;
  int names = leaf_ok && mark_count == 1 && mark == 'm' && probe_count == 1 &&
              probe_mask == 7;
  // The same descriptor reads back what the third and fourth instances appended,
  // because the slot belongs to this instance and the offset is this
  // descriptor's own. The last byte came from a write through a host handle two
  // execs away, so the length is what proves that write reached the slot.
  if (lseek(descriptor, 0, SEEK_SET) != 0) {
    ok = 0;
  }
  char back[4];
  int back_count = read(descriptor, back, 4);
  if (back_count != 4 || back[0] != 'A' || back[1] != 'B' || back[2] != 'C' ||
      back[3] != 'Z') {
    ok = 0;
  }
  close(descriptor);
  // The host held one reference for the nested descriptor and dropped it when
  // the nested program finished, so the last close frees the slot here.
  if (unlink("nested") != 0) {
    ok = 0;
  }
  int reopen = open("nested", O_RDONLY, 0);
  if (reopen >= 0) {
    close(reopen);
    ok = 0;
  }
  // The name the script created still holds its bytes here, and the private
  // names of the two middle programs never reached this table.
  int shared = open("named", O_RDONLY, 0);
  char pair[2];
  int pair_count = shared >= 0 ? read(shared, pair, 2) : -1;
  if (shared >= 0) {
    close(shared);
  }
  if (pair_count != 2 || pair[0] != 'x' || pair[1] != 'y') {
    names = 0;
  }
  if (open("middle", O_RDONLY, 0) >= 0) {
    names = 0;
  }
  if (open("leafonly", O_RDONLY, 0) >= 0) {
    names = 0;
  }
  if (unlink("named") != 0) {
    names = 0;
  }
  if (open("named", O_RDONLY, 0) >= 0) {
    names = 0;
  }
  *ok_out = ok;
  *name_out = names && ok;
  return 0;
}

// The stage forks until the process table is full. Every accepted stage execs
// `/bin/hold`, and each of them parks on the same input pipe, so no slot frees
// while the next fork is made. The eighth fork finds no process entry and
// reports minus one. The parent then writes one byte per stage, which is what
// the kernel slot peak line uses to show that seven execs were out at once.
static int run_slot_limit(int *ok_out) {
  int feed[2];
  int children[7];
  *ok_out = 0;
  if (pipe(feed) != 0) {
    return 0;
  }
  for (int index = 0; index < 7; index++) {
    children[index] = start_stage("/bin/hold", feed[0], -1);
    if (children[index] < 0) {
      close(feed[0]);
      close(feed[1]);
      return 0;
    }
  }
  close(feed[0]);
  // The eighth fork has no process table entry, so the call itself is the test.
  // A child that ever appears leaves the script at once.
  int extra = fork();
  if (extra == 0) {
    return -builtin_missing;
  }
  int refused = extra < 0 ? 1 : 0;
  int released = 1;
  for (int index = 0; index < 7; index++) {
    if (write(feed[1], "x", 1) != 1) {
      released = 0;
    }
  }
  int status = 0;
  int accepted = 1;
  for (int index = 0; index < 7; index++) {
    waitpid(children[index], &status, 0);
    if (((status >> 8) & 0xff) != 0) {
      accepted = 0;
    }
  }
  close(feed[1]);
  *ok_out = refused && released && accepted;
  return 0;
}

// The same descriptor is opened again, moved to the end, written once and put
// back at the start, so lseek is exercised in both directions. The unlink then
// drops the name while this descriptor stays open. Two other names fill the
// table, so the slot the unlinked file holds is the only thing that keeps a new
// open from finding room. The bytes are read back through the open descriptor,
// and only the close releases the slot.
static int run_file_probe(int *ok_out) {
  *ok_out = 0;
  int descriptor = open("uppercased", O_RDWR, 0);
  if (descriptor < 0) {
    return 0;
  }
  if (lseek(descriptor, 0, SEEK_END) != 2) {
    close(descriptor);
    return 0;
  }
  if (write(descriptor, "?", 1) != 1) {
    close(descriptor);
    return 0;
  }
  if (lseek(descriptor, 0, SEEK_SET) != 0) {
    close(descriptor);
    return 0;
  }
  char buffer[4];
  if (read(descriptor, buffer, 4) != 3) {
    close(descriptor);
    return 0;
  }
  if (buffer[0] != 'H' || buffer[1] != 'I' || buffer[2] != '?') {
    close(descriptor);
    return 0;
  }
  int first = open("keep1", O_WRONLY | O_CREAT | O_TRUNC, 0644);
  int second = open("keep2", O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (first < 0 || second < 0) {
    close(descriptor);
    return 0;
  }
  close(first);
  close(second);
  if (unlink("uppercased") != 0) {
    close(descriptor);
    return 0;
  }
  // The table is full and the unlinked slot is held by the descriptor above, so
  // a new name has nowhere to go.
  int blocked = open("reuse", O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (blocked >= 0) {
    close(blocked);
    close(descriptor);
    return 0;
  }
  if (lseek(descriptor, 0, SEEK_SET) != 0) {
    close(descriptor);
    return 0;
  }
  if (read(descriptor, buffer, 4) != 3) {
    close(descriptor);
    return 0;
  }
  if (buffer[0] != 'H' || buffer[1] != 'I' || buffer[2] != '?') {
    close(descriptor);
    return 0;
  }
  close(descriptor);
  // The last descriptor is gone, so the slot is free and the name is not.
  int reused = open("reuse", O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (reused < 0) {
    return 0;
  }
  close(reused);
  if (open("uppercased", O_RDONLY, 0) >= 0) {
    return 0;
  }
  if (unlink("uppercased") == 0) {
    return 0;
  }
  *ok_out = 1;
  return 0;
}

int prog_child(int initial) {
  int ready = 0;
  int program_ok = 0;
  int builtin_ok = 0;
  int overlap_ok = 0;
  int nested_ok = 0;
  int nested_file_ok = 0;
  int nested_name_ok = 0;
  int queue_ok = 0;
  int slot_ok = 0;
  int redirect_ok = 0;
  int file_ok = 0;
  int ignored = 0;
  int stage = run_pipeline(pipeline_program, &ready, &program_ok);
  if (stage < 0) {
    return run_builtin(-stage);
  }
  stage = run_pipeline(pipeline_builtin, &ignored, &builtin_ok);
  if (stage < 0) {
    return run_builtin(-stage);
  }
  stage = run_overlap_line(overlap_line, &overlap_ok);
  if (stage < 0) {
    return run_builtin(-stage);
  }
  stage = run_queue_line(queue_line, &queue_ok);
  if (stage < 0) {
    return run_builtin(-stage);
  }
  stage = run_nested_line(&nested_ok);
  if (stage < 0) {
    return run_builtin(-stage);
  }
  stage = run_nested_file_line(&nested_file_ok, &nested_name_ok);
  if (stage < 0) {
    return run_builtin(-stage);
  }
  stage = run_slot_limit(&slot_ok);
  if (stage < 0) {
    return run_builtin(-stage);
  }
  stage = run_redirect_line(redirect_line, 2, &redirect_ok);
  if (stage < 0) {
    return run_builtin(-stage);
  }
  stage = run_file_probe(&file_ok);
  if (stage < 0) {
    return run_builtin(-stage);
  }
  int missing_ok = find_builtin("nosuch") == builtin_missing ? 1 : 0;
  return nested_name_ok * 1000000000 + queue_ok * 100000000 +
         nested_file_ok * 10000000 + slot_ok * 1000000 + nested_ok * 100000 +
         overlap_ok * 10000 + ready * 1000 + program_ok * 100 +
         builtin_ok * 10 + (redirect_ok && file_ok && missing_ok ? 1 : 0);
}

int em_x11_program_main(int argument_bytes) {
  if (forkable_kernel_parse_arguments(argument_bytes) != 0) {
    return -1;
  }
  void *root = prog_child_coro(0);
  return forkable_kernel_run(root);
}

int em_x11_program_status(void) { return forkable_kernel_run_status(); }
