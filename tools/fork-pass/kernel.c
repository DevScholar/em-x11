// Two process kernel for the fork demo. The active image is the address space
// of the running process. Every saved image is a byte copy at the same base,
// so no pointer inside a frame needs relocation for the switch.
#include <string.h>

#define FORKABLE_IMAGE_SIZE 65536
#define FORKABLE_MAX_PROCESSES 8
#define FORKABLE_HEADER_SIZE 16
#define FORKABLE_QUEUE_SIZE 64
#define FORKABLE_MAX_DEPTH 16
#define FORKABLE_PRIVATE_MAX 2048
#define FORKABLE_STATIC_MAX 8192
#define FORKABLE_PRISTINE_SLOT FORKABLE_MAX_PROCESSES
#define FORKABLE_ARENA_MAX 16384
#define FORKABLE_MAX_GAPS 4
#define FORKABLE_PATH_MAX 128
#define FORKABLE_ARGUMENT_MAX 1024
#define FORKABLE_ARGUMENT_COUNT 8
#define FORKABLE_ENV_COUNT 8
#define FORKABLE_FD_MAX 16
#define FORKABLE_PIPE_COUNT 4
#define FORKABLE_PIPE_SIZE 128
#define FORKABLE_FD_READ 1
#define FORKABLE_FD_WRITE 2
#define FORKABLE_FD_RELAY 3
#define FORKABLE_FD_RELAY_READ 4
#define FORKABLE_IO_NONE 0
#define FORKABLE_IO_READ 1
#define FORKABLE_IO_WRITE 2
#define FORKABLE_IO_POLL 3
#define FORKABLE_IO_SELECT 4
#define FORKABLE_POLLIN 1
#define FORKABLE_POLLOUT 4
#define FORKABLE_POLLHUP 16
#define FORKABLE_O_NONBLOCK 2048
#define FORKABLE_F_GETFL 3
#define FORKABLE_F_SETFL 4
#define FORKABLE_POLLFD_SIZE 8
#define FORKABLE_STATE_FREE 0
#define FORKABLE_STATE_RUNNABLE 1
#define FORKABLE_STATE_EXITED 2
#define FORKABLE_STATE_BLOCKED 3
#define FORKABLE_STATE_EXEC 4
#define FORKABLE_STATE_IO 5
#define FORKABLE_WNOHANG 1
#define FORKABLE_RUN_DONE 1
#define FORKABLE_RUN_EXEC 2
#define FORKABLE_RUN_HOST_WRITE 3
#define FORKABLE_RUN_HOST_READ 4
#define FORKABLE_NO_EXEC -1

// Globals in this section stay shared by every process. Everything else that
// is mutable is listed in forkable_private_regions and copied with the image.
#define FORKABLE_SHARED __attribute__((section("forkable_shared")))

typedef struct {
  int done;
  int result;
  void *child;
  void *next;
} forkable_promise_t;

typedef struct {
  void *address;
  unsigned int size;
} forkable_private_region_t;

typedef struct {
  unsigned char *start;
  unsigned char *end;
} forkable_gap_t;

typedef struct {
  unsigned int frame_count;
  void *frame_head;
  unsigned int reserved[2];
} forkable_image_header_t;

typedef struct {
  int used;
  int start;
  int count;
  int readers;
  int writers;
  unsigned char data[FORKABLE_PIPE_SIZE];
} forkable_pipe_t;

typedef struct {
  int pid;
  int parent_pid;
  int fork_result;
  int state;
  int exit_code;
  int slot;
  int depth;
  int max_depth;
  int wait_active;
  int wait_target;
  int wait_options;
  int wait_result;
  int wait_status;
  int io_mode;
  int io_fd;
  void *io_buffer;
  int io_count;
  int io_result;
  int io_timeout;
  void *io_read_set;
  void *io_write_set;
  void *io_except_set;
  void *io_timeout_pointer;
  int fd_mode[FORKABLE_FD_MAX];
  int fd_pipe[FORKABLE_FD_MAX];
  int fd_flags[FORKABLE_FD_MAX];
  void *stack[FORKABLE_MAX_DEPTH];
} forkable_process_t;

extern forkable_promise_t *forkable_frame_promise(void *frame);
extern void forkable_frame_resume(void *frame);
extern int forkable_frame_done(void *frame);
extern int forkable_frame_result(void *frame);
extern void *forkable_frame_child(void *frame);
extern forkable_private_region_t *forkable_private_regions;
extern unsigned int forkable_private_region_count;
extern forkable_private_region_t *forkable_shared_regions;
extern unsigned int forkable_shared_region_count;

// Both symbols come from the linker and only exist when libc is in the module.
// A weak undefined data symbol resolves to zero, so the kernel can ask for the
// libc path and fall back to the descriptor table when it is not there.
extern unsigned char __heap_base __attribute__((weak));
extern void *sbrk(int increment) __attribute__((weak));

static unsigned char forkable_active[FORKABLE_IMAGE_SIZE] FORKABLE_SHARED;
static unsigned char forkable_saved[FORKABLE_MAX_PROCESSES][FORKABLE_IMAGE_SIZE] FORKABLE_SHARED;
static unsigned char forkable_private_saved[FORKABLE_MAX_PROCESSES + 1][FORKABLE_PRIVATE_MAX]
    FORKABLE_SHARED;
static unsigned int forkable_private_saved_size[FORKABLE_MAX_PROCESSES + 1]
    FORKABLE_SHARED;
static unsigned char forkable_static_saved[FORKABLE_MAX_PROCESSES + 1][FORKABLE_STATIC_MAX]
    FORKABLE_SHARED;
static unsigned int forkable_static_saved_size[FORKABLE_MAX_PROCESSES + 1] FORKABLE_SHARED;
static unsigned char forkable_arena_saved[FORKABLE_MAX_PROCESSES][FORKABLE_ARENA_MAX]
    FORKABLE_SHARED;
static unsigned int forkable_arena_saved_size[FORKABLE_MAX_PROCESSES] FORKABLE_SHARED;
static forkable_gap_t forkable_gaps[FORKABLE_MAX_GAPS] FORKABLE_SHARED;
static int forkable_gap_count FORKABLE_SHARED;
static int forkable_libc_mode FORKABLE_SHARED;
static unsigned int forkable_static_bytes FORKABLE_SHARED;
static unsigned int forkable_arena_bytes FORKABLE_SHARED;
static int forkable_debug_libc_overflow FORKABLE_SHARED;
static unsigned int forkable_saved_size[FORKABLE_MAX_PROCESSES] FORKABLE_SHARED;
static forkable_process_t forkable_processes[FORKABLE_MAX_PROCESSES] FORKABLE_SHARED;
static unsigned int forkable_active_offset FORKABLE_SHARED = FORKABLE_HEADER_SIZE;
static int forkable_current FORKABLE_SHARED;
static int forkable_next_pid FORKABLE_SHARED = 2;
static int forkable_fork_pending FORKABLE_SHARED;
static int forkable_debug_waits FORKABLE_SHARED;
static unsigned char forkable_pristine[FORKABLE_IMAGE_SIZE] FORKABLE_SHARED;
static unsigned int forkable_pristine_offset FORKABLE_SHARED;
static int forkable_pristine_valid FORKABLE_SHARED;
static int forkable_exec_pending FORKABLE_SHARED;
static void *(*forkable_exec_entry)(int) FORKABLE_SHARED;
static int forkable_debug_execs FORKABLE_SHARED;
static int forkable_exec_path_pending FORKABLE_SHARED;
static char forkable_exec_path_buffer[FORKABLE_PATH_MAX] FORKABLE_SHARED;
static char forkable_exec_argument_block[FORKABLE_ARGUMENT_MAX] FORKABLE_SHARED;
static char *forkable_exec_argument_storage[FORKABLE_ARGUMENT_COUNT]
    FORKABLE_SHARED;
static char *forkable_exec_environment_storage[FORKABLE_ENV_COUNT]
    FORKABLE_SHARED;
static int forkable_exec_argument_count FORKABLE_SHARED;
static int forkable_exec_environment_count FORKABLE_SHARED;
static int forkable_exec_overflow FORKABLE_SHARED;
static int forkable_exec_index FORKABLE_SHARED = FORKABLE_NO_EXEC;
static int forkable_run_status FORKABLE_SHARED = FORKABLE_RUN_DONE;

// What the program in this instance sees as its start state. It belongs to the
// instance, not to a process, so it is shared and stays out of the per process
// region table.
const char *forkable_start_path FORKABLE_SHARED;
int forkable_start_argc FORKABLE_SHARED;
char **forkable_start_argv FORKABLE_SHARED;
int forkable_start_envc FORKABLE_SHARED;
char **forkable_start_envp FORKABLE_SHARED;

// Pipes are instance wide. Each process holds fd numbers that point at one of
// these slots, so a fork copies the table and bumps the reference counts.
static forkable_pipe_t forkable_pipes[FORKABLE_PIPE_COUNT] FORKABLE_SHARED;
static int forkable_host_write_fd FORKABLE_SHARED;
static int forkable_host_write_token FORKABLE_SHARED;
static const void *forkable_host_write_buffer FORKABLE_SHARED;
static int forkable_host_write_size FORKABLE_SHARED;
static char forkable_host_buffer[FORKABLE_PIPE_SIZE] FORKABLE_SHARED;
static int forkable_host_read_fd FORKABLE_SHARED;
static int forkable_host_read_token FORKABLE_SHARED;
static const void *forkable_host_read_buffer FORKABLE_SHARED;
static int forkable_host_read_size FORKABLE_SHARED;
static int forkable_relay_valid[FORKABLE_FD_MAX] FORKABLE_SHARED;
static int forkable_relay_token[FORKABLE_FD_MAX] FORKABLE_SHARED;
static int forkable_relay_read_valid[FORKABLE_FD_MAX] FORKABLE_SHARED;
static int forkable_exec_fd_count FORKABLE_SHARED;
static int forkable_exec_fds[FORKABLE_FD_MAX] FORKABLE_SHARED;
static int forkable_exec_fd_modes[FORKABLE_FD_MAX] FORKABLE_SHARED;
static int forkable_exec_fd_tokens[FORKABLE_FD_MAX] FORKABLE_SHARED;
static int forkable_debug_requests FORKABLE_SHARED;
static int forkable_debug_pending FORKABLE_SHARED;
static int forkable_debug_private_overflow FORKABLE_SHARED;
static int forkable_debug_depth_overflow FORKABLE_SHARED;
static unsigned int forkable_private_total FORKABLE_SHARED;
static int forkable_queue[FORKABLE_QUEUE_SIZE] FORKABLE_SHARED;
static int forkable_queue_head FORKABLE_SHARED;
static int forkable_queue_tail FORKABLE_SHARED;

void *forkable_alloc(int size) {
  unsigned int aligned = ((unsigned int)size + 7u) & ~7u;
  void *block = forkable_active + forkable_active_offset;
  forkable_active_offset += aligned;
  return block;
}

void forkable_register_frame(void *frame) {
  forkable_image_header_t *header = (forkable_image_header_t *)forkable_active;
  forkable_promise_t *promise = forkable_frame_promise(frame);
  promise->next = header->frame_head;
  header->frame_head = frame;
  header->frame_count++;
}

void forkable_kernel_request_fork(void) {
  forkable_fork_pending = 1;
  forkable_debug_requests++;
}

int forkable_kernel_debug_requests(void) { return forkable_debug_requests; }

int forkable_kernel_debug_pending(void) { return forkable_debug_pending; }

int forkable_kernel_debug_overflow(void) { return forkable_debug_private_overflow; }

int forkable_kernel_debug_waits(void) { return forkable_debug_waits; }

int forkable_kernel_debug_depth(void) { return forkable_debug_depth_overflow; }

int forkable_kernel_private_size(void) { return (int)forkable_private_total; }

int forkable_kernel_private_regions(void) { return (int)forkable_private_region_count; }

int forkable_kernel_libc_mode(void) { return forkable_libc_mode; }

int forkable_kernel_static_bytes(void) { return (int)forkable_static_bytes; }

int forkable_kernel_arena_bytes(void) { return (int)forkable_arena_bytes; }

int forkable_kernel_libc_overflow(void) { return forkable_debug_libc_overflow; }

int forkable_kernel_fork_result(void) {
  return forkable_processes[forkable_current].fork_result;
}

int forkable_getpid(void) { return forkable_processes[forkable_current].pid; }

static void save_private(int slot) {
  unsigned int offset = 0;
  for (unsigned int index = 0; index < forkable_private_region_count; index++) {
    forkable_private_region_t *region = &forkable_private_regions[index];
    if (offset + region->size > FORKABLE_PRIVATE_MAX) {
      forkable_debug_private_overflow = 1;
      break;
    }
    unsigned char *source = (unsigned char *)region->address;
    for (unsigned int byte = 0; byte < region->size; byte++) {
      forkable_private_saved[slot][offset + byte] = source[byte];
    }
    offset += region->size;
  }
  forkable_private_saved_size[slot] = offset;
}

static void load_private(int slot) {
  unsigned int offset = 0;
  for (unsigned int index = 0; index < forkable_private_region_count; index++) {
    forkable_private_region_t *region = &forkable_private_regions[index];
    if (offset + region->size > FORKABLE_PRIVATE_MAX) {
      forkable_debug_private_overflow = 1;
      break;
    }
    unsigned char *target = (unsigned char *)region->address;
    for (unsigned int byte = 0; byte < region->size; byte++) {
      target[byte] = forkable_private_saved[slot][offset + byte];
    }
    offset += region->size;
  }
}

static void add_gap(unsigned char *start, unsigned char *end) {
  if (start >= end || forkable_gap_count >= FORKABLE_MAX_GAPS) {
    return;
  }
  forkable_gaps[forkable_gap_count].start = start;
  forkable_gaps[forkable_gap_count].end = end;
  forkable_gap_count++;
  forkable_static_bytes += (unsigned int)(end - start);
}

// The static data of the program and of libc lies between the lowest mutable
// program global and the heap base. The kernel state is inside that span and
// has to stay shared, so the copy covers the span minus the shared section.
// Without libc the heap base is zero and the kernel keeps the descriptor path.
static void build_static_gaps(void) {
  forkable_gap_count = 0;
  forkable_static_bytes = 0;
  forkable_libc_mode = 0;
  unsigned char *heapBase = (unsigned char *)&__heap_base;
  if (heapBase == 0 || sbrk == 0 || forkable_private_region_count == 0) {
    return;
  }

  unsigned char *lowest = heapBase;
  for (unsigned int index = 0; index < forkable_private_region_count; index++) {
    unsigned char *address = (unsigned char *)forkable_private_regions[index].address;
    if (address < lowest) {
      lowest = address;
    }
  }

  unsigned char *sharedStart = 0;
  unsigned char *sharedEnd = 0;
  for (unsigned int index = 0; index < forkable_shared_region_count; index++) {
    unsigned char *address = (unsigned char *)forkable_shared_regions[index].address;
    unsigned char *limit = address + forkable_shared_regions[index].size;
    if (sharedStart == 0 || address < sharedStart) {
      sharedStart = address;
    }
    if (limit > sharedEnd) {
      sharedEnd = limit;
    }
  }

  unsigned char *cursor = lowest;
  if (sharedStart != 0 && sharedStart > cursor && sharedStart < heapBase) {
    add_gap(cursor, sharedStart);
    cursor = sharedEnd < heapBase ? sharedEnd : heapBase;
  } else if (sharedStart != 0 && sharedStart <= cursor && sharedEnd > cursor) {
    cursor = sharedEnd < heapBase ? sharedEnd : heapBase;
  }
  add_gap(cursor, heapBase);

  if (forkable_static_bytes > FORKABLE_STATIC_MAX) {
    forkable_debug_libc_overflow = 1;
    forkable_gap_count = 0;
    forkable_static_bytes = 0;
    return;
  }
  forkable_libc_mode = 1;
}

static unsigned int arena_size(void) {
  unsigned char *heapBase = (unsigned char *)&__heap_base;
  if (sbrk == 0 || heapBase == 0) {
    return 0;
  }
  unsigned char *current = (unsigned char *)sbrk(0);
  if (current <= heapBase) {
    return 0;
  }
  return (unsigned int)(current - heapBase);
}

static void save_libc_state(int slot) {
  if (!forkable_libc_mode) {
    return;
  }
  unsigned int offset = 0;
  for (int index = 0; index < forkable_gap_count; index++) {
    unsigned char *cursor = forkable_gaps[index].start;
    while (cursor < forkable_gaps[index].end) {
      forkable_static_saved[slot][offset++] = *cursor++;
    }
  }
  forkable_static_saved_size[slot] = offset;

  unsigned int size = arena_size();
  if (size > FORKABLE_ARENA_MAX) {
    forkable_debug_libc_overflow = 1;
    size = FORKABLE_ARENA_MAX;
  }
  unsigned char *heapBase = (unsigned char *)&__heap_base;
  for (unsigned int byte = 0; byte < size; byte++) {
    forkable_arena_saved[slot][byte] = heapBase[byte];
  }
  forkable_arena_saved_size[slot] = size;
  if (size > forkable_arena_bytes) {
    forkable_arena_bytes = size;
  }
}

static void load_libc_state(int slot) {
  if (!forkable_libc_mode) {
    return;
  }
  unsigned int offset = 0;
  for (int index = 0; index < forkable_gap_count; index++) {
    unsigned char *cursor = forkable_gaps[index].start;
    while (cursor < forkable_gaps[index].end) {
      *cursor++ = forkable_static_saved[slot][offset++];
    }
  }

  unsigned int size = forkable_arena_saved_size[slot];
  unsigned char *heapBase = (unsigned char *)&__heap_base;
  for (unsigned int byte = 0; byte < size; byte++) {
    heapBase[byte] = forkable_arena_saved[slot][byte];
  }
}

static void save_image(int index) {
  int slot = forkable_processes[index].slot;
  unsigned int size = forkable_active_offset;
  forkable_saved_size[slot] = size;
  for (unsigned int byte = 0; byte < size; byte++) {
    forkable_saved[slot][byte] = forkable_active[byte];
  }
  save_private(slot);
  save_libc_state(slot);
}

static void load_image(int index) {
  int slot = forkable_processes[index].slot;
  unsigned int size = forkable_saved_size[slot];
  for (unsigned int byte = 0; byte < size; byte++) {
    forkable_active[byte] = forkable_saved[slot][byte];
  }
  forkable_active_offset = size;
  load_private(slot);
  load_libc_state(slot);
}

static void queue_push(int index);

static int run_turns(void);

static void close_all_fds(int index);

static int try_reap_child(forkable_process_t *parent) {
  for (int index = 0; index < FORKABLE_MAX_PROCESSES; index++) {
    forkable_process_t *child = &forkable_processes[index];
    if (child->state != FORKABLE_STATE_EXITED) {
      continue;
    }
    if (child->parent_pid != parent->pid) {
      continue;
    }
    if (parent->wait_target > 0 && child->pid != parent->wait_target) {
      continue;
    }
    int pid = child->pid;
    parent->wait_status = (child->exit_code & 0xff) << 8;
    child->state = FORKABLE_STATE_FREE;
    child->pid = 0;
    child->parent_pid = 0;
    child->exit_code = 0;
    return pid;
  }
  return 0;
}

static int count_children(int pid) {
  int count = 0;
  for (int index = 0; index < FORKABLE_MAX_PROCESSES; index++) {
    forkable_process_t *child = &forkable_processes[index];
    if (child->state != FORKABLE_STATE_FREE && child->parent_pid == pid) {
      count++;
    }
  }
  return count;
}

static void wake_waiting_parent(int parent_pid) {
  for (int index = 0; index < FORKABLE_MAX_PROCESSES; index++) {
    forkable_process_t *parent = &forkable_processes[index];
    if (parent->pid != parent_pid || parent->state != FORKABLE_STATE_BLOCKED) {
      continue;
    }
    int reaped = try_reap_child(parent);
    if (reaped != 0) {
      parent->wait_result = reaped;
      parent->wait_active = 0;
      parent->state = FORKABLE_STATE_RUNNABLE;
      queue_push(index);
    }
    return;
  }
}

// The pristine copy is the state before any frame exists, so an exec can hand
// the new program the data segment its own static initializers describe.
void forkable_kernel_init(void) {
  build_static_gaps();
  memcpy(forkable_pristine, forkable_active, FORKABLE_IMAGE_SIZE);
  forkable_pristine_offset = forkable_active_offset;
  save_private(FORKABLE_PRISTINE_SLOT);
  save_libc_state(FORKABLE_PRISTINE_SLOT);
  forkable_pristine_valid = 1;
}

void forkable_kernel_request_exec(void *(*entry)(int)) {
  forkable_exec_pending = 1;
  forkable_exec_entry = entry;
}

int forkable_kernel_debug_execs(void) { return forkable_debug_execs; }

// The second instance path. The caller passes a path, an argument vector and an
// environment vector. The kernel copies the strings out of the calling process
// image, because the host cannot read pointers in that instance by itself, then
// parks the process and reports the strings to the host. The host looks the
// path up in its own table, starts the module, writes the same strings into the
// new instance and hands the exit code back. The strings and the code are
// kernel state, so the two instances share nothing else.
static int copy_argument_string(char *destination, unsigned int capacity,
                                unsigned int *offset, const char *source) {
  while (*source != 0) {
    if (*offset + 1 >= capacity) {
      return -1;
    }
    destination[(*offset)++] = *source++;
  }
  destination[(*offset)++] = 0;
  return 0;
}

void forkable_kernel_request_exec_path(const char *path,
                                       const char *const *argv,
                                       const char *const *envp) {
  unsigned int used = 0;
  unsigned int pathUsed = 0;
  forkable_exec_argument_count = 0;
  forkable_exec_environment_count = 0;
  forkable_exec_overflow = 0;
  forkable_exec_path_buffer[0] = 0;
  forkable_exec_argument_block[0] = 0;
  if (path == 0 || copy_argument_string(forkable_exec_path_buffer,
                                       FORKABLE_PATH_MAX, &pathUsed,
                                       path) != 0) {
    forkable_exec_overflow = 1;
  }
  if (argv != 0) {
    for (int index = 0; index < FORKABLE_ARGUMENT_COUNT && argv[index] != 0;
         index++) {
      char *start = forkable_exec_argument_block + used;
      if (copy_argument_string(forkable_exec_argument_block,
                               FORKABLE_ARGUMENT_MAX, &used,
                               argv[index]) != 0) {
        forkable_exec_overflow = 1;
        break;
      }
      forkable_exec_argument_storage[forkable_exec_argument_count++] = start;
    }
  }
  if (envp != 0) {
    for (int index = 0; index < FORKABLE_ENV_COUNT && envp[index] != 0;
         index++) {
      char *start = forkable_exec_argument_block + used;
      if (copy_argument_string(forkable_exec_argument_block,
                               FORKABLE_ARGUMENT_MAX, &used,
                               envp[index]) != 0) {
        forkable_exec_overflow = 1;
        break;
      }
      forkable_exec_environment_storage[forkable_exec_environment_count++] =
          start;
    }
  }
  forkable_start_path = forkable_exec_path_buffer;
  forkable_start_argc = forkable_exec_argument_count;
  forkable_start_argv = forkable_exec_argument_storage;
  forkable_start_envc = forkable_exec_environment_count;
  forkable_start_envp = forkable_exec_environment_storage;
  forkable_exec_path_pending = 1;
}

int forkable_kernel_run_status(void) { return forkable_run_status; }

const char *forkable_kernel_exec_path(void) {
  return forkable_exec_path_buffer;
}

int forkable_kernel_exec_argc(void) { return forkable_exec_argument_count; }

const char *forkable_kernel_exec_argv(int index) {
  if (index < 0 || index >= forkable_exec_argument_count) {
    return 0;
  }
  return forkable_exec_argument_storage[index];
}

int forkable_kernel_exec_envc(void) { return forkable_exec_environment_count; }

const char *forkable_kernel_exec_env(int index) {
  if (index < 0 || index >= forkable_exec_environment_count) {
    return 0;
  }
  return forkable_exec_environment_storage[index];
}

// The host fills this block in the new instance before the program starts. The
// layout is the path, then the argument strings, then one empty string, then
// the environment strings, then one empty string. Every string is NUL
// terminated, and the size the host reports bounds the walk.
char *forkable_kernel_argument_block(void) {
  return forkable_exec_argument_block;
}

int forkable_kernel_argument_capacity(void) { return FORKABLE_ARGUMENT_MAX; }

int forkable_kernel_parse_arguments(int size) {
  if (size <= 0 || size > FORKABLE_ARGUMENT_MAX) {
    return -1;
  }
  char *end = forkable_exec_argument_block + size;
  char *cursor = forkable_exec_argument_block;
  forkable_start_path = cursor;
  while (cursor < end && *cursor != 0) {
    cursor++;
  }
  if (cursor >= end) {
    return -1;
  }
  cursor++;
  forkable_start_argv = forkable_exec_argument_storage;
  forkable_start_argc = 0;
  while (cursor < end && *cursor != 0 &&
         forkable_start_argc < FORKABLE_ARGUMENT_COUNT) {
    forkable_start_argv[forkable_start_argc++] = cursor;
    while (cursor < end && *cursor != 0) {
      cursor++;
    }
    cursor++;
  }
  if (cursor < end && *cursor == 0) {
    cursor++;
  }
  forkable_start_envp = forkable_exec_environment_storage;
  forkable_start_envc = 0;
  while (cursor < end && *cursor != 0 &&
         forkable_start_envc < FORKABLE_ENV_COUNT) {
    forkable_start_envp[forkable_start_envc++] = cursor;
    while (cursor < end && *cursor != 0) {
      cursor++;
    }
    cursor++;
  }
  return 0;
}

void forkable_kernel_complete_exec(int code) {
  int index = forkable_exec_index;
  if (index < 0) {
    return;
  }
  forkable_exec_index = FORKABLE_NO_EXEC;
  close_all_fds(index);
  forkable_processes[index].exit_code = code;
  forkable_processes[index].state = FORKABLE_STATE_EXITED;
  wake_waiting_parent(forkable_processes[index].parent_pid);
}

// A process that blocks on a pipe is woken when the other side moves bytes or
// closes an end. The request stays in the process entry, so the next turn
// re-evaluates it from the current pipe state.
static void wake_pipe(int pipe_index) {
  for (int index = 0; index < FORKABLE_MAX_PROCESSES; index++) {
    forkable_process_t *process = &forkable_processes[index];
    if (process->state != FORKABLE_STATE_BLOCKED) {
      continue;
    }
    if (process->io_mode == FORKABLE_IO_NONE) {
      continue;
    }
    int fd = process->io_fd;
    if (fd < 0 || fd >= FORKABLE_FD_MAX) {
      continue;
    }
    if (process->fd_mode[fd] == 0 || process->fd_pipe[fd] != pipe_index) {
      continue;
    }
    process->state = FORKABLE_STATE_RUNNABLE;
    queue_push(index);
  }
  // A process inside poll or select waits on a set of descriptors, not on one
  // pipe, so any pipe change makes it re-evaluate the whole set.
  for (int index = 0; index < FORKABLE_MAX_PROCESSES; index++) {
    forkable_process_t *process = &forkable_processes[index];
    if (process->state != FORKABLE_STATE_BLOCKED) {
      continue;
    }
    if (process->io_mode != FORKABLE_IO_POLL &&
        process->io_mode != FORKABLE_IO_SELECT) {
      continue;
    }
    process->state = FORKABLE_STATE_RUNNABLE;
    queue_push(index);
  }
}

static void close_fd(int index, int fd) {
  forkable_process_t *process = &forkable_processes[index];
  if (fd < 0 || fd >= FORKABLE_FD_MAX) {
    return;
  }
  int mode = process->fd_mode[fd];
  if (mode == 0) {
    return;
  }
  int pipe_index = process->fd_pipe[fd];
  process->fd_mode[fd] = 0;
  process->fd_flags[fd] = 0;
  // A relayed descriptor points at a pipe in the other instance, so there is no
  // reference count here to drop.
  if (mode == FORKABLE_FD_RELAY || mode == FORKABLE_FD_RELAY_READ) {
    return;
  }
  if (pipe_index < 0 || pipe_index >= FORKABLE_PIPE_COUNT) {
    return;
  }
  forkable_pipe_t *pipe = &forkable_pipes[pipe_index];
  if (mode == FORKABLE_FD_READ) {
    pipe->readers--;
  }
  if (mode == FORKABLE_FD_WRITE) {
    pipe->writers--;
  }
  if (pipe->readers == 0 && pipe->writers == 0 && pipe->count == 0) {
    pipe->used = 0;
  }
  wake_pipe(pipe_index);
}

static void close_all_fds(int index) {
  for (int fd = 0; fd < FORKABLE_FD_MAX; fd++) {
    close_fd(index, fd);
  }
}

int forkable_kernel_pipe(int *fds) {
  forkable_process_t *process = &forkable_processes[forkable_current];
  int pipe_index = -1;
  for (int index = 0; index < FORKABLE_PIPE_COUNT; index++) {
    if (!forkable_pipes[index].used) {
      pipe_index = index;
      break;
    }
  }
  if (pipe_index < 0 || fds == 0) {
    return -1;
  }
  int read_fd = -1;
  int write_fd = -1;
  for (int fd = 3; fd < FORKABLE_FD_MAX; fd++) {
    if (process->fd_mode[fd] != 0) {
      continue;
    }
    if (read_fd < 0) {
      read_fd = fd;
    } else {
      write_fd = fd;
      break;
    }
  }
  if (read_fd < 0 || write_fd < 0) {
    return -1;
  }
  forkable_pipe_t *pipe = &forkable_pipes[pipe_index];
  pipe->used = 1;
  pipe->start = 0;
  pipe->count = 0;
  pipe->readers = 1;
  pipe->writers = 1;
  process->fd_mode[read_fd] = FORKABLE_FD_READ;
  process->fd_pipe[read_fd] = pipe_index;
  process->fd_mode[write_fd] = FORKABLE_FD_WRITE;
  process->fd_pipe[write_fd] = pipe_index;
  fds[0] = read_fd;
  fds[1] = write_fd;
  return 0;
}

int forkable_kernel_dup2(int oldfd, int newfd) {
  forkable_process_t *process = &forkable_processes[forkable_current];
  if (oldfd < 0 || oldfd >= FORKABLE_FD_MAX || newfd < 0 ||
      newfd >= FORKABLE_FD_MAX) {
    return -1;
  }
  if (process->fd_mode[oldfd] == 0) {
    return -1;
  }
  if (oldfd == newfd) {
    return newfd;
  }
  close_fd(forkable_current, newfd);
  process->fd_mode[newfd] = process->fd_mode[oldfd];
  process->fd_pipe[newfd] = process->fd_pipe[oldfd];
  process->fd_flags[newfd] = process->fd_flags[oldfd];
  int pipe_index = process->fd_pipe[newfd];
  if (pipe_index >= 0 && pipe_index < FORKABLE_PIPE_COUNT) {
    if (process->fd_mode[newfd] == FORKABLE_FD_READ) {
      forkable_pipes[pipe_index].readers++;
    }
    if (process->fd_mode[newfd] == FORKABLE_FD_WRITE) {
      forkable_pipes[pipe_index].writers++;
    }
  }
  return newfd;
}

int forkable_kernel_close(int fd) {
  if (fd < 0 || fd >= FORKABLE_FD_MAX) {
    return -1;
  }
  if (forkable_processes[forkable_current].fd_mode[fd] == 0) {
    return -1;
  }
  close_fd(forkable_current, fd);
  return 0;
}

void forkable_kernel_request_read(int fd, void *buffer, int count) {
  forkable_process_t *process = &forkable_processes[forkable_current];
  process->io_mode = FORKABLE_IO_READ;
  process->io_fd = fd;
  process->io_buffer = buffer;
  process->io_count = count;
}

int forkable_kernel_read_result(void) {
  return forkable_processes[forkable_current].io_result;
}

void forkable_kernel_request_write(int fd, const void *buffer, int count) {
  forkable_process_t *process = &forkable_processes[forkable_current];
  process->io_mode = FORKABLE_IO_WRITE;
  process->io_fd = fd;
  process->io_buffer = (void *)buffer;
  process->io_count = count;
}

int forkable_kernel_write_result(void) {
  return forkable_processes[forkable_current].io_result;
}

int forkable_kernel_write_fd(void) { return forkable_host_write_fd; }

int forkable_kernel_write_token(void) { return forkable_host_write_token; }

const void *forkable_kernel_write_address(void) {
  return forkable_host_write_buffer;
}

int forkable_kernel_write_size(void) { return forkable_host_write_size; }

void forkable_kernel_write_complete(int count) {
  forkable_process_t *process = &forkable_processes[forkable_current];
  process->io_result = count;
  process->io_mode = FORKABLE_IO_NONE;
  process->state = FORKABLE_STATE_RUNNABLE;
  queue_push(forkable_current);
}

char *forkable_kernel_host_buffer(void) { return forkable_host_buffer; }

int forkable_kernel_host_capacity(void) { return FORKABLE_PIPE_SIZE; }

// The second instance forwards a write to the pipe that lives here. The host
// copies the bytes into the staging buffer first, so this only appends what
// fits and wakes the blocked reader.
int forkable_kernel_host_write(int token, int size) {
  if (token < 0 || token >= FORKABLE_PIPE_COUNT) {
    return -1;
  }
  forkable_pipe_t *pipe = &forkable_pipes[token];
  if (!pipe->used) {
    return -1;
  }
  int space = FORKABLE_PIPE_SIZE - pipe->count;
  if (size > space) {
    size = space;
  }
  for (int byte = 0; byte < size; byte++) {
    pipe->data[(pipe->start + pipe->count) % FORKABLE_PIPE_SIZE] =
        (unsigned char)forkable_host_buffer[byte];
    pipe->count++;
  }
  wake_pipe(token);
  return size;
}

// A descriptor is readable when the pipe holds bytes or no writer is left. A
// relayed end is always ready, because the bytes live in the other instance and
// only the host can reach them.
static int fd_read_ready(int index, int fd) {
  forkable_process_t *process = &forkable_processes[index];
  if (fd < 0 || fd >= FORKABLE_FD_MAX) {
    return 0;
  }
  int mode = process->fd_mode[fd];
  if (mode == FORKABLE_FD_RELAY_READ) {
    return 1;
  }
  if (mode != FORKABLE_FD_READ) {
    return 0;
  }
  forkable_pipe_t *pipe = &forkable_pipes[process->fd_pipe[fd]];
  return pipe->count > 0 || pipe->writers == 0;
}

static int fd_write_ready(int index, int fd) {
  forkable_process_t *process = &forkable_processes[index];
  if (fd < 0 || fd >= FORKABLE_FD_MAX) {
    return 0;
  }
  int mode = process->fd_mode[fd];
  if (mode == FORKABLE_FD_RELAY) {
    return 1;
  }
  if (mode != FORKABLE_FD_WRITE) {
    return 0;
  }
  forkable_pipe_t *pipe = &forkable_pipes[process->fd_pipe[fd]];
  return pipe->count < FORKABLE_PIPE_SIZE || pipe->readers == 0;
}

int forkable_kernel_fcntl(int fd, int command, int argument) {
  forkable_process_t *process = &forkable_processes[forkable_current];
  if (fd < 0 || fd >= FORKABLE_FD_MAX || process->fd_mode[fd] == 0) {
    return -1;
  }
  if (command == FORKABLE_F_GETFL) {
    return process->fd_flags[fd];
  }
  if (command == FORKABLE_F_SETFL) {
    process->fd_flags[fd] = argument & FORKABLE_O_NONBLOCK;
    return 0;
  }
  return -1;
}

void forkable_kernel_request_poll(void *descriptors, int count, int timeout) {
  forkable_process_t *process = &forkable_processes[forkable_current];
  process->io_mode = FORKABLE_IO_POLL;
  process->io_buffer = descriptors;
  process->io_count = count;
  process->io_timeout = timeout;
  process->io_result = 0;
}

int forkable_kernel_poll_result(void) {
  return forkable_processes[forkable_current].io_result;
}

void forkable_kernel_request_select(int count, void *read_set, void *write_set,
                                    void *except_set, void *timeout) {
  forkable_process_t *process = &forkable_processes[forkable_current];
  process->io_mode = FORKABLE_IO_SELECT;
  process->io_count = count;
  process->io_read_set = read_set;
  process->io_write_set = write_set;
  process->io_except_set = except_set;
  process->io_timeout_pointer = timeout;
  process->io_result = 0;
}

int forkable_kernel_select_result(void) {
  return forkable_processes[forkable_current].io_result;
}

// The second instance cannot reach the pipe, so the host carries the bytes. It
// reads this end, then returns the count through read_complete.
int forkable_kernel_read_fd(void) { return forkable_host_read_fd; }

int forkable_kernel_read_token(void) { return forkable_host_read_token; }

const void *forkable_kernel_read_address(void) { return forkable_host_read_buffer; }

int forkable_kernel_read_size(void) { return forkable_host_read_size; }

int forkable_kernel_host_read(int token, int size) {
  if (token < 0 || token >= FORKABLE_PIPE_COUNT) {
    return -1;
  }
  forkable_pipe_t *pipe = &forkable_pipes[token];
  if (!pipe->used) {
    return -1;
  }
  if (pipe->count == 0) {
    return pipe->writers == 0 ? 0 : -1;
  }
  int take = size < pipe->count ? size : pipe->count;
  for (int byte = 0; byte < take; byte++) {
    forkable_host_buffer[byte] =
        (char)pipe->data[(pipe->start + byte) % FORKABLE_PIPE_SIZE];
  }
  pipe->start = (pipe->start + take) % FORKABLE_PIPE_SIZE;
  pipe->count -= take;
  wake_pipe(token);
  return take;
}

void forkable_kernel_read_complete(int count) {
  forkable_process_t *process = &forkable_processes[forkable_current];
  process->io_result = count;
  process->io_mode = FORKABLE_IO_NONE;
  process->state = FORKABLE_STATE_RUNNABLE;
  // The host wrote the bytes into the live image, so they need a saved copy.
  save_image(forkable_current);
  queue_push(forkable_current);
}

void forkable_kernel_attach_relay_read(int fd, int token) {
  if (fd < 0 || fd >= FORKABLE_FD_MAX) {
    return;
  }
  forkable_relay_read_valid[fd] = 1;
  forkable_relay_token[fd] = token;
}

// The relay table is filled before the second instance runs its kernel, because
// the run resets the process table. kernel_run copies it into process zero.
void forkable_kernel_attach_relay(int fd, int token) {
  if (fd < 0 || fd >= FORKABLE_FD_MAX) {
    return;
  }
  forkable_relay_valid[fd] = 1;
  forkable_relay_token[fd] = token;
}

static void export_exec_descriptors(int index) {
  forkable_process_t *process = &forkable_processes[index];
  forkable_exec_fd_count = 0;
  for (int fd = 0; fd < FORKABLE_FD_MAX; fd++) {
    int mode = process->fd_mode[fd];
    if (mode != FORKABLE_FD_READ && mode != FORKABLE_FD_WRITE) {
      continue;
    }
    forkable_exec_fds[forkable_exec_fd_count] = fd;
    forkable_exec_fd_modes[forkable_exec_fd_count] = mode;
    forkable_exec_fd_tokens[forkable_exec_fd_count] = process->fd_pipe[fd];
    forkable_exec_fd_count++;
  }
}

int forkable_kernel_exec_fd_count(void) { return forkable_exec_fd_count; }

int forkable_kernel_exec_fd(int index) {
  if (index < 0 || index >= forkable_exec_fd_count) {
    return -1;
  }
  return forkable_exec_fds[index];
}

int forkable_kernel_exec_fd_mode(int index) {
  if (index < 0 || index >= forkable_exec_fd_count) {
    return 0;
  }
  return forkable_exec_fd_modes[index];
}

int forkable_kernel_exec_fd_token(int index) {
  if (index < 0 || index >= forkable_exec_fd_count) {
    return -1;
  }
  return forkable_exec_fd_tokens[index];
}

void forkable_kernel_request_wait(int target, int *status, int options) {
  (void)status;
  forkable_process_t *process = &forkable_processes[forkable_current];
  process->wait_active = 1;
  process->wait_target = target;
  process->wait_options = options;
}

int forkable_kernel_wait_result(void) {
  return forkable_processes[forkable_current].wait_result;
}

// The status is handed back while the parent image is active, because the
// pointer belongs to the parent frame and the wake happens under the child.
void forkable_kernel_wait_status(int *status) {
  if (status != 0) {
    *status = forkable_processes[forkable_current].wait_status;
  }
}

static void queue_push(int index) {
  if (forkable_queue_tail < FORKABLE_QUEUE_SIZE) {
    forkable_queue[forkable_queue_tail++] = index;
  }
}

static int queue_pop(void) {
  if (forkable_queue_head >= forkable_queue_tail) {
    return -1;
  }
  return forkable_queue[forkable_queue_head++];
}

static int allocate_process_slot(void) {
  for (int index = 0; index < FORKABLE_MAX_PROCESSES; index++) {
    if (forkable_processes[index].state == FORKABLE_STATE_FREE) {
      return index;
    }
  }
  return -1;
}

static void copy_saved_image(int from_slot, int to_slot) {
  unsigned int size = forkable_saved_size[from_slot];
  for (unsigned int byte = 0; byte < size; byte++) {
    forkable_saved[to_slot][byte] = forkable_saved[from_slot][byte];
  }
  forkable_saved_size[to_slot] = size;
  unsigned int private_size = forkable_private_saved_size[from_slot];
  for (unsigned int byte = 0; byte < private_size; byte++) {
    forkable_private_saved[to_slot][byte] = forkable_private_saved[from_slot][byte];
  }
  forkable_private_saved_size[to_slot] = private_size;
  unsigned int static_size = forkable_static_saved_size[from_slot];
  for (unsigned int byte = 0; byte < static_size; byte++) {
    forkable_static_saved[to_slot][byte] = forkable_static_saved[from_slot][byte];
  }
  forkable_static_saved_size[to_slot] = static_size;
  unsigned int arena_size = forkable_arena_saved_size[from_slot];
  for (unsigned int byte = 0; byte < arena_size; byte++) {
    forkable_arena_saved[to_slot][byte] = forkable_arena_saved[from_slot][byte];
  }
  forkable_arena_saved_size[to_slot] = arena_size;
}

int forkable_kernel_run(void *root) {
  // The root ramp runs before this call, so a pipe created there already sits
  // in process zero. Keep that descriptor table across the reset.
  int ramp_fd_mode[FORKABLE_FD_MAX];
  int ramp_fd_pipe[FORKABLE_FD_MAX];
  int ramp_fd_flags[FORKABLE_FD_MAX];
  for (int fd = 0; fd < FORKABLE_FD_MAX; fd++) {
    ramp_fd_mode[fd] = forkable_processes[0].fd_mode[fd];
    ramp_fd_pipe[fd] = forkable_processes[0].fd_pipe[fd];
    ramp_fd_flags[fd] = forkable_processes[0].fd_flags[fd];
  }
  for (int index = 0; index < FORKABLE_MAX_PROCESSES; index++) {
    forkable_processes[index].state = FORKABLE_STATE_FREE;
    forkable_processes[index].slot = index;
    forkable_processes[index].exit_code = 0;
    forkable_processes[index].wait_active = 0;
    forkable_processes[index].wait_target = 0;
    forkable_processes[index].wait_options = 0;
    forkable_processes[index].wait_result = 0;
    forkable_processes[index].wait_status = 0;
    forkable_processes[index].io_mode = FORKABLE_IO_NONE;
    forkable_processes[index].io_result = 0;
    for (int fd = 0; fd < FORKABLE_FD_MAX; fd++) {
      forkable_processes[index].fd_mode[fd] = 0;
      forkable_processes[index].fd_pipe[fd] = 0;
      forkable_processes[index].fd_flags[fd] = 0;
    }
  }
  for (int index = 0; index < FORKABLE_PIPE_COUNT; index++) {
    if (forkable_pipes[index].readers == 0 &&
        forkable_pipes[index].writers == 0) {
      forkable_pipes[index].used = 0;
    }
  }
  for (int fd = 0; fd < FORKABLE_FD_MAX; fd++) {
    forkable_processes[0].fd_mode[fd] = ramp_fd_mode[fd];
    forkable_processes[0].fd_pipe[fd] = ramp_fd_pipe[fd];
    forkable_processes[0].fd_flags[fd] = ramp_fd_flags[fd];
  }
  forkable_queue_head = 0;
  forkable_queue_tail = 0;
  forkable_next_pid = 2;
  forkable_current = 0;
  forkable_debug_waits = 0;
  forkable_private_total = 0;
  for (unsigned int index = 0; index < forkable_private_region_count; index++) {
    forkable_private_total += forkable_private_regions[index].size;
  }
  if (forkable_private_total > FORKABLE_PRIVATE_MAX) {
    forkable_debug_private_overflow = 1;
  }
  build_static_gaps();

  forkable_processes[0].pid = 1;
  forkable_processes[0].parent_pid = 0;
  forkable_processes[0].state = FORKABLE_STATE_RUNNABLE;
  forkable_processes[0].depth = 1;
  forkable_processes[0].max_depth = 1;
  forkable_processes[0].stack[0] = root;
  for (int fd = 0; fd < FORKABLE_FD_MAX; fd++) {
    if (forkable_relay_valid[fd]) {
      forkable_processes[0].fd_mode[fd] = FORKABLE_FD_RELAY;
      forkable_processes[0].fd_pipe[fd] = forkable_relay_token[fd];
    }
    if (forkable_relay_read_valid[fd]) {
      forkable_processes[0].fd_mode[fd] = FORKABLE_FD_RELAY_READ;
      forkable_processes[0].fd_pipe[fd] = forkable_relay_token[fd];
    }
  }

  // The root ramp already ran to its first suspend, so a child frame may be
  // waiting. It goes on top of the parent and runs first.
  void *firstChild = forkable_frame_child(root);
  if (firstChild != 0 && forkable_processes[0].depth < FORKABLE_MAX_DEPTH) {
    forkable_processes[0].stack[forkable_processes[0].depth++] = firstChild;
    forkable_processes[0].max_depth = forkable_processes[0].depth;
  }

  save_image(0);
  queue_push(0);
  forkable_run_status = FORKABLE_RUN_DONE;
  return run_turns();
}

static int run_turns(void) {
  int window = -1;
  while ((window = queue_pop()) >= 0) {
    forkable_process_t *process = &forkable_processes[window];
    if (process->state != FORKABLE_STATE_RUNNABLE) {
      continue;
    }
    forkable_current = window;
    load_image(window);

    // One turn resumes one frame, the top of the shadow stack. Nothing below
    // it runs, so the tree never lives on the wasm call stack. A fork can be
    // pending before the first turn when the ramp itself reached the fork
    // suspend, and then the frame must not be resumed before the copy. A frame
    // parked on a descriptor request is resumed only after the kernel has
    // completed that request, so the call reads a fresh result.
    void *frame = process->stack[process->depth - 1];
    if (!forkable_fork_pending && !forkable_frame_done(frame) &&
        process->io_mode == FORKABLE_IO_NONE) {
      forkable_frame_resume(frame);
    }
    save_image(window);

    // A host exec hands the turn back to the host. The calling process waits
    // in the exec state until the host reports the exit code of the instance
    // that ran the new program. A request that did not fit the kernel buffers
    // is refused before the host is asked to start anything.
    if (forkable_exec_path_pending) {
      forkable_exec_path_pending = 0;
      forkable_debug_execs++;
      if (forkable_exec_overflow) {
        process->exit_code = -1;
        process->state = FORKABLE_STATE_EXITED;
        wake_waiting_parent(process->parent_pid);
        continue;
      }
      forkable_exec_index = window;
      export_exec_descriptors(window);
      process->state = FORKABLE_STATE_EXEC;
      forkable_run_status = FORKABLE_RUN_EXEC;
      break;
    }

    if (forkable_exec_pending) {
      forkable_exec_pending = 0;
      forkable_debug_execs++;
      if (!forkable_pristine_valid) {
        process->exit_code = -1;
        process->state = FORKABLE_STATE_EXITED;
        wake_waiting_parent(process->parent_pid);
        continue;
      }
      memcpy(forkable_active, forkable_pristine, FORKABLE_IMAGE_SIZE);
      forkable_active_offset = forkable_pristine_offset;
      load_private(FORKABLE_PRISTINE_SLOT);
      load_libc_state(FORKABLE_PRISTINE_SLOT);
      void *new_root = forkable_exec_entry(0);
      process->depth = 1;
      process->max_depth = 1;
      process->stack[0] = new_root;
      save_image(window);
      queue_push(window);
      continue;
    }

    if (process->io_mode == FORKABLE_IO_POLL) {
      unsigned char *table = (unsigned char *)process->io_buffer;
      int ready = 0;
      for (int entry = 0; entry < process->io_count; entry++) {
        unsigned char *slot = table + entry * FORKABLE_POLLFD_SIZE;
        int fd = 0;
        short events = 0;
        short revents = 0;
        memcpy(&fd, slot, sizeof fd);
        memcpy(&events, slot + 4, sizeof events);
        if (fd >= 0) {
          if ((events & FORKABLE_POLLIN) != 0) {
            if (fd_read_ready(window, fd)) {
              revents = (short)(revents | FORKABLE_POLLIN);
            }
            if (fd < FORKABLE_FD_MAX &&
                process->fd_mode[fd] == FORKABLE_FD_READ) {
              forkable_pipe_t *pipe = &forkable_pipes[process->fd_pipe[fd]];
              if (pipe->writers == 0) {
                revents = (short)(revents | FORKABLE_POLLHUP);
              }
            }
          }
          if ((events & FORKABLE_POLLOUT) != 0 && fd_write_ready(window, fd)) {
            revents = (short)(revents | FORKABLE_POLLOUT);
          }
        }
        if (revents != 0) {
          ready++;
        }
        memcpy(slot + 6, &revents, sizeof revents);
      }
      // A positive timeout has no clock to wait on here, so it parks the same
      // way a negative one does.
      if (ready > 0 || process->io_timeout == 0) {
        process->io_result = ready;
        process->io_mode = FORKABLE_IO_NONE;
        save_image(window);
        queue_push(window);
        continue;
      }
      process->state = FORKABLE_STATE_BLOCKED;
      continue;
    }

    if (process->io_mode == FORKABLE_IO_SELECT) {
      unsigned char *sets[3];
      sets[0] = (unsigned char *)process->io_read_set;
      sets[1] = (unsigned char *)process->io_write_set;
      sets[2] = (unsigned char *)process->io_except_set;
      int count = process->io_count;
      if (count > FORKABLE_FD_MAX) {
        count = FORKABLE_FD_MAX;
      }
      int ready = 0;
      for (int which = 0; which < 3; which++) {
        if (sets[which] == 0) {
          continue;
        }
        for (int descriptor = 0; descriptor < count; descriptor++) {
          int mask = 1 << (descriptor & 7);
          if ((sets[which][descriptor >> 3] & mask) == 0) {
            continue;
          }
          int hit = which == 0
                        ? fd_read_ready(window, descriptor)
                        : (which == 1 ? fd_write_ready(window, descriptor) : 0);
          if (hit) {
            ready++;
          }
        }
      }
      int wait = 0;
      if (process->io_timeout_pointer != 0) {
        int seconds = *(int *)process->io_timeout_pointer;
        int microseconds = *((int *)process->io_timeout_pointer + 1);
        wait = seconds != 0 || microseconds != 0;
      }
      if (ready == 0 && wait) {
        process->state = FORKABLE_STATE_BLOCKED;
        continue;
      }
      // The bit is cleared only when the call returns, because a blocked call
      // re-evaluates the original set on the next turn.
      for (int which = 0; which < 3; which++) {
        if (sets[which] == 0) {
          continue;
        }
        for (int descriptor = 0; descriptor < count; descriptor++) {
          int mask = 1 << (descriptor & 7);
          if ((sets[which][descriptor >> 3] & mask) == 0) {
            continue;
          }
          int hit = which == 0
                        ? fd_read_ready(window, descriptor)
                        : (which == 1 ? fd_write_ready(window, descriptor) : 0);
          if (!hit) {
            sets[which][descriptor >> 3] &= (unsigned char)~mask;
          }
        }
      }
      process->io_result = ready;
      process->io_mode = FORKABLE_IO_NONE;
      save_image(window);
      queue_push(window);
      continue;
    }

    if (process->io_mode == FORKABLE_IO_READ) {
      int fd = process->io_fd;
      int mode = (fd >= 0 && fd < FORKABLE_FD_MAX) ? process->fd_mode[fd] : 0;
      if (mode == FORKABLE_FD_RELAY_READ) {
        // The bytes sit in the pipe in the first instance, so the host copies
        // them into this image and reports how many it took.
        forkable_host_read_fd = fd;
        forkable_host_read_token = process->fd_pipe[fd];
        forkable_host_read_buffer = process->io_buffer;
        forkable_host_read_size = process->io_count;
        process->state = FORKABLE_STATE_IO;
        forkable_run_status = FORKABLE_RUN_HOST_READ;
        break;
      }
      if (mode != FORKABLE_FD_READ) {
        process->io_result = -1;
        process->io_mode = FORKABLE_IO_NONE;
        queue_push(window);
        continue;
      }
      int pipe_index = process->fd_pipe[fd];
      forkable_pipe_t *pipe = &forkable_pipes[pipe_index];
      if (pipe->count > 0) {
        int take = process->io_count < pipe->count ? process->io_count
                                                   : pipe->count;
        unsigned char *target = (unsigned char *)process->io_buffer;
        for (int byte = 0; byte < take; byte++) {
          target[byte] =
              pipe->data[(pipe->start + byte) % FORKABLE_PIPE_SIZE];
        }
        pipe->start = (pipe->start + take) % FORKABLE_PIPE_SIZE;
        pipe->count -= take;
        process->io_result = take;
        process->io_mode = FORKABLE_IO_NONE;
        // The bytes went into the active image, so they have to reach the saved
        // copy before the next process is loaded.
        save_image(window);
        wake_pipe(pipe_index);
        queue_push(window);
        continue;
      }
      // No data left and no writer left is the end of the stream.
      if (pipe->writers == 0) {
        process->io_result = 0;
        process->io_mode = FORKABLE_IO_NONE;
        queue_push(window);
        continue;
      }
      if ((process->fd_flags[fd] & FORKABLE_O_NONBLOCK) != 0) {
        process->io_result = -1;
        process->io_mode = FORKABLE_IO_NONE;
        queue_push(window);
        continue;
      }
      process->state = FORKABLE_STATE_BLOCKED;
      continue;
    }

    if (process->io_mode == FORKABLE_IO_WRITE) {
      int fd = process->io_fd;
      int mode = (fd >= 0 && fd < FORKABLE_FD_MAX) ? process->fd_mode[fd] : 0;
      if (mode == FORKABLE_FD_RELAY) {
        // The descriptor belongs to a pipe in the first instance. Hand the
        // bytes to the host, which forwards them and resumes this process.
        forkable_host_write_fd = fd;
        forkable_host_write_token = process->fd_pipe[fd];
        forkable_host_write_buffer = process->io_buffer;
        forkable_host_write_size = process->io_count;
        process->state = FORKABLE_STATE_IO;
        forkable_run_status = FORKABLE_RUN_HOST_WRITE;
        break;
      }
      if (mode != FORKABLE_FD_WRITE) {
        process->io_result = -1;
        process->io_mode = FORKABLE_IO_NONE;
        queue_push(window);
        continue;
      }
      int pipe_index = process->fd_pipe[fd];
      forkable_pipe_t *pipe = &forkable_pipes[pipe_index];
      int space = FORKABLE_PIPE_SIZE - pipe->count;
      if (space > 0) {
        int take = process->io_count < space ? process->io_count : space;
        const unsigned char *source = (const unsigned char *)process->io_buffer;
        for (int byte = 0; byte < take; byte++) {
          pipe->data[(pipe->start + pipe->count) % FORKABLE_PIPE_SIZE] =
              source[byte];
          pipe->count++;
        }
        process->io_result = take;
        process->io_mode = FORKABLE_IO_NONE;
        wake_pipe(pipe_index);
        queue_push(window);
        continue;
      }
      if (pipe->readers == 0) {
        process->io_result = -1;
        process->io_mode = FORKABLE_IO_NONE;
        queue_push(window);
        continue;
      }
      if ((process->fd_flags[fd] & FORKABLE_O_NONBLOCK) != 0) {
        process->io_result = -1;
        process->io_mode = FORKABLE_IO_NONE;
        queue_push(window);
        continue;
      }
      process->state = FORKABLE_STATE_BLOCKED;
      continue;
    }

    if (process->wait_active) {
      int reaped = try_reap_child(process);
      if (reaped != 0) {
        process->wait_result = reaped;
        process->wait_active = 0;
        queue_push(window);
        continue;
      }
      if (count_children(process->pid) == 0) {
        process->wait_result = -1;
        process->wait_active = 0;
        queue_push(window);
        continue;
      }
      // WNOHANG never blocks, it reports that nothing has exited yet.
      if ((process->wait_options & FORKABLE_WNOHANG) != 0) {
        process->wait_result = 0;
        process->wait_active = 0;
        queue_push(window);
        continue;
      }
      process->state = FORKABLE_STATE_BLOCKED;
      forkable_debug_waits++;
      continue;
    }

    if (forkable_frame_done(frame)) {
      process->depth--;
      if (process->depth == 0) {
        process->exit_code = forkable_frame_result(frame);
        close_all_fds(window);
        process->state = FORKABLE_STATE_EXITED;
        wake_waiting_parent(process->parent_pid);
        continue;
      }
      queue_push(window);
      continue;
    }

    void *nextFrame = forkable_frame_child(frame);
    if (nextFrame != 0) {
      if (process->depth >= FORKABLE_MAX_DEPTH) {
        forkable_debug_depth_overflow = 1;
        process->exit_code = -1;
        process->state = FORKABLE_STATE_EXITED;
        continue;
      }
      process->stack[process->depth++] = nextFrame;
      if (process->depth > process->max_depth) {
        process->max_depth = process->depth;
      }
      queue_push(window);
      continue;
    }

    if (forkable_fork_pending) {
      forkable_fork_pending = 0;
      forkable_debug_pending++;
      int child_index = allocate_process_slot();
      if (child_index < 0) {
        continue;
      }
      forkable_process_t *child = &forkable_processes[child_index];
      child->pid = forkable_next_pid++;
      child->parent_pid = process->pid;
      child->state = FORKABLE_STATE_RUNNABLE;
      child->slot = child_index;
      child->fork_result = 0;
      child->exit_code = 0;
      child->depth = process->depth;
      child->max_depth = process->max_depth;
      for (int level = 0; level < process->depth; level++) {
        child->stack[level] = process->stack[level];
      }
      // A forked child inherits the descriptor table, and every inherited end
      // counts as one more holder of that pipe.
      child->io_mode = FORKABLE_IO_NONE;
      child->io_result = 0;
      for (int fd = 0; fd < FORKABLE_FD_MAX; fd++) {
        child->fd_mode[fd] = process->fd_mode[fd];
        child->fd_pipe[fd] = process->fd_pipe[fd];
        child->fd_flags[fd] = process->fd_flags[fd];
        int pipe_index = child->fd_pipe[fd];
        if (pipe_index < 0 || pipe_index >= FORKABLE_PIPE_COUNT) {
          continue;
        }
        if (child->fd_mode[fd] == FORKABLE_FD_READ) {
          forkable_pipes[pipe_index].readers++;
        }
        if (child->fd_mode[fd] == FORKABLE_FD_WRITE) {
          forkable_pipes[pipe_index].writers++;
        }
      }
      copy_saved_image(process->slot, child->slot);
      process->fork_result = child->pid;
      queue_push(child_index);
      queue_push(window);
    } else {
      queue_push(window);
    }
  }
  if (forkable_queue_head >= forkable_queue_tail) {
    forkable_queue_head = 0;
    forkable_queue_tail = 0;
  }
  return forkable_processes[0].exit_code;
}

// The host calls this after it has run the new program and knows its exit code.
// The queue and the process table are already set up, so the loop continues
// from where the exec stopped it.
int forkable_kernel_resume(void) {
  forkable_run_status = FORKABLE_RUN_DONE;
  return run_turns();
}

static int find_process(int pid) {
  for (int index = 0; index < FORKABLE_MAX_PROCESSES; index++) {
    if (forkable_processes[index].state != FORKABLE_STATE_FREE &&
        forkable_processes[index].pid == pid) {
      return index;
    }
  }
  return -1;
}

int forkable_kernel_exit(int pid) {
  int index = find_process(pid);
  if (index < 0) {
    return -1;
  }
  return forkable_processes[index].exit_code;
}

int forkable_kernel_frames(int pid) {
  int index = find_process(pid);
  if (index < 0) {
    return -1;
  }
  forkable_image_header_t *header =
      (forkable_image_header_t *)forkable_saved[forkable_processes[index].slot];
  return (int)header->frame_count;
}

int forkable_kernel_max_depth(int pid) {
  int index = find_process(pid);
  if (index < 0) {
    return -1;
  }
  return forkable_processes[index].max_depth;
}

int forkable_kernel_walk(int pid) {
  int index = find_process(pid);
  if (index < 0) {
    return -1;
  }
  load_image(index);
  forkable_image_header_t *header = (forkable_image_header_t *)forkable_active;
  int count = 0;
  for (void *frame = header->frame_head; frame != 0;
       frame = forkable_frame_promise(frame)->next) {
    count++;
  }
  return count;
}
