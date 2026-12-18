// Two process kernel for the fork demo. The active image is the address space
// of the running process. Every saved image is a byte copy at the same base,
// so no pointer inside a frame needs relocation for the switch.
#include <signal.h>
#include <string.h>

static int drive_turns(void);
static void relay_wait_push(int index);

#define FORKABLE_IMAGE_SIZE 65536
#define FORKABLE_MAX_PROCESSES 8
#define FORKABLE_HEADER_SIZE 16
#define FORKABLE_QUEUE_SIZE 64
#define FORKABLE_MAX_DEPTH 16
#define FORKABLE_PRIVATE_MAX 2048
#define FORKABLE_STATIC_MAX 8192
#define FORKABLE_PRISTINE_SLOT FORKABLE_MAX_PROCESSES
// The arena is the range from __heap_base to the current break. Every process
// holds a copy of it, so the cap costs one stride per slot in the data segment
// and a fork past it is refused instead of handing the child bytes that the
// parent still writes.
#ifndef FORKABLE_ARENA_MAX
#define FORKABLE_ARENA_MAX (1024u * 1024u)
#endif
#define FORKABLE_MAX_GAPS 4
#define FORKABLE_PATH_MAX 128
#define FORKABLE_ARGUMENT_MAX 1024
#define FORKABLE_ARGUMENT_COUNT 8
#define FORKABLE_ENV_COUNT 8
#define FORKABLE_FD_MAX 16
#define FORKABLE_PIPE_COUNT 8
#define FORKABLE_PIPE_SIZE 128
#define FORKABLE_FD_READ 1
#define FORKABLE_FD_WRITE 2
#define FORKABLE_FD_RELAY 3
#define FORKABLE_FD_RELAY_READ 4
#define FORKABLE_FD_FILE 5
// A file descriptor that a nested program inherited. The slot lives in the
// instance that opened the file, so every access goes through the host.
#define FORKABLE_FD_FILE_REMOTE 6
#define FORKABLE_O_WRONLY 1
#define FORKABLE_O_RDWR 2
#define FORKABLE_O_CREAT 64
#define FORKABLE_O_TRUNC 512
#define FORKABLE_SEEK_SET 0
#define FORKABLE_SEEK_CUR 1
#define FORKABLE_SEEK_END 2
// The file table holds small named files inside the instance. A redirection in
// the shell demo needs a place to put a command output and read it back, and
// this table is that place.
#define FORKABLE_FILE_COUNT 4
#define FORKABLE_FILE_SIZE 128
#define FORKABLE_FILE_NAME 32
#define FORKABLE_IO_NONE 0
#define FORKABLE_IO_READ 1
#define FORKABLE_IO_WRITE 2
#define FORKABLE_IO_POLL 3
#define FORKABLE_IO_SELECT 4
#define FORKABLE_IO_SUSPEND 5
// open and unlink resolve a name, which can live in another instance, so both
// park the frame the same way a read does.
#define FORKABLE_IO_OPEN 6
#define FORKABLE_IO_UNLINK 7
#define FORKABLE_POLLIN 1
#define FORKABLE_POLLOUT 4
#define FORKABLE_POLLHUP 16
#define FORKABLE_O_NONBLOCK 2048
#define FORKABLE_O_CLOEXEC 524288
#define FORKABLE_F_GETFD 1
#define FORKABLE_F_SETFD 2
#define FORKABLE_FD_CLOEXEC 1
#define FORKABLE_F_GETFL 3
#define FORKABLE_F_SETFL 4
#define FORKABLE_POLLFD_SIZE 8
#define FORKABLE_SIGUSR1 10
#define FORKABLE_SIGUSR2 12
#define FORKABLE_SIGPIPE 13
#define FORKABLE_SIGTERM 15
#define FORKABLE_SIGNAL_SLOTS 16
#define FORKABLE_SIGNAL_MASK 0xffffu
#define FORKABLE_SIG_BLOCK 0
#define FORKABLE_SIG_UNBLOCK 1
#define FORKABLE_SIG_SETMASK 2
#define FORKABLE_SIG_DFL 0
// Emscripten uses -2 for SIG_IGN because 1 is a valid function address.
#define FORKABLE_SIG_IGN -2
// Emscripten reports WASI errno numbers, not the Linux ones. EINTR is 27 and
// EPIPE is 64 in wasi/api.h, so the kernel must not use 4 and 32.
#define FORKABLE_EINTR 27
// WASI numbers, like EINTR. EAGAIN is 6, EPIPE is 64 and ENOENT is 44.
#define FORKABLE_EAGAIN 6
#define FORKABLE_EPIPE 64
#define FORKABLE_ENOMEM 48
#define FORKABLE_ENOENT 44
#define FORKABLE_EINVAL 28
#define FORKABLE_SA_RESTART 0x10000000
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
#define FORKABLE_RUN_HOST_SIGNAL 5
#define FORKABLE_RUN_STEP 6
#define FORKABLE_RUN_BLOCKED 7
#define FORKABLE_RUN_HOST_FILE_READ 8
#define FORKABLE_RUN_HOST_FILE_WRITE 9
// A name that a nested program wants resolved. The table belongs to the
// instance that opened the file, so the host looks the name up there and hands
// the caller a handle for the slot it found or created.
#define FORKABLE_RUN_HOST_OPEN 10
#define FORKABLE_RUN_HOST_UNLINK 11
// The wake kind is a bitmask, so one poll answer moves readers and writers of
// the same pipe together.
#define FORKABLE_WAKE_READER_SHIFT 32
#define FORKABLE_WAKE_WRITER_SHIFT 40
#define FORKABLE_NO_EXEC -1
// One slot per exec that is out at the same time. A shell that starts a
// pipeline without waiting between stages can have two programs running before
// either one answers, so one slot is not enough.
#define FORKABLE_EXEC_SLOT_COUNT 8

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

// A named file belongs to the instance, like a pipe. A descriptor of FILE mode
// points at one slot, and the byte offset lives in the process descriptor
// table, so a fork and a dup2 carry it the same way they carry the mode. The
// open count is how many descriptors point at the slot. An unlinked file keeps
// its bytes and its slot until the last one closes, which is what makes a read
// through an open descriptor survive the unlink.
typedef struct {
  int used;
  int open_count;
  int size;
  char name[FORKABLE_FILE_NAME];
  unsigned char data[FORKABLE_FILE_SIZE];
} forkable_file_t;

// One exec slot holds everything the host needs to start a program for a
// process that stopped on a path exec. The strings are copied out of the
// process image before the host sees them, and the descriptor list is the set
// of pipe ends the program inherits.
typedef struct {
  int used;
  int process_index;
  int argument_count;
  int environment_count;
  char path[FORKABLE_PATH_MAX];
  char argument_block[FORKABLE_ARGUMENT_MAX];
  char *argument_storage[FORKABLE_ARGUMENT_COUNT];
  char *environment_storage[FORKABLE_ENV_COUNT];
  int fd_count;
  int fd_number[FORKABLE_FD_MAX];
  int fd_mode[FORKABLE_FD_MAX];
  int fd_token[FORKABLE_FD_MAX];
  int fd_offset[FORKABLE_FD_MAX];
  int fd_file_size[FORKABLE_FD_MAX];
} forkable_exec_slot_t;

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
  int io_offset;
  int io_result;
  int io_timeout;
  // open keeps two more arguments than a read or a write, so the request
  // carries them in the process entry until the turn resolves the name.
  int io_flags;
  int io_permission;
  unsigned int signal_pending;
  unsigned int signal_blocked;
  unsigned int signal_saved_blocked;
  unsigned int signal_handler_mask[FORKABLE_SIGNAL_SLOTS];
  int signal_flags[FORKABLE_SIGNAL_SLOTS];
  void *signal_handler[FORKABLE_SIGNAL_SLOTS];
  void *io_read_set;
  void *io_write_set;
  void *io_except_set;
  void *io_timeout_pointer;
  int fd_mode[FORKABLE_FD_MAX];
  int fd_pipe[FORKABLE_FD_MAX];
  int fd_flags[FORKABLE_FD_MAX];
  int fd_cloexec[FORKABLE_FD_MAX];
  int fd_offset[FORKABLE_FD_MAX];
  // The size of the file behind a remote descriptor. A nested program only
  // knows the size the slot carried at exec time plus its own writes, because
  // the bytes themselves stay in the instance that opened the file.
  int fd_file_size[FORKABLE_FD_MAX];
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

// A module can provide this poll from JavaScript, so an instance that runs on
// its own can still take a wake or a signal the host queued for it. The answer is
// wide enough for two signals and a wake mask per direction, zero when nothing
// waits. A build without the hook returns zero and pays nothing for it.
#ifdef FORKABLE_HOST_POLL
extern long long forkable_host_poll_signal(void);

static long long poll_host_signal(void) { return forkable_host_poll_signal(); }
#else
static long long poll_host_signal(void) { return 0; }
#endif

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
// The pristine slot sits one past the process slots, like the private and
// static tables, so the arena table carries the same extra entry.
static unsigned char forkable_arena_saved[FORKABLE_MAX_PROCESSES + 1][FORKABLE_ARENA_MAX]
    FORKABLE_SHARED;
static unsigned int forkable_arena_saved_size[FORKABLE_MAX_PROCESSES + 1]
    FORKABLE_SHARED;
static forkable_gap_t forkable_gaps[FORKABLE_MAX_GAPS] FORKABLE_SHARED;
static int forkable_gap_count FORKABLE_SHARED;
static int forkable_libc_mode FORKABLE_SHARED;
static unsigned int forkable_static_bytes FORKABLE_SHARED;
static unsigned int forkable_arena_bytes FORKABLE_SHARED;
static int forkable_debug_libc_overflow FORKABLE_SHARED;
static int forkable_debug_arena_refused FORKABLE_SHARED;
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
static int forkable_run_status FORKABLE_SHARED = FORKABLE_RUN_DONE;
// A signal to a process that exec'd out of this instance goes to the host,
// which carries it to the module that runs the new program.
// A negative budget runs until the queue drains, a positive one stops after
// that many turns so the host can act between them.
static int forkable_turn_budget FORKABLE_SHARED = -1;
static int forkable_remote_signal_pending FORKABLE_SHARED;
static int forkable_remote_signal_pid FORKABLE_SHARED;
static int forkable_remote_signal_number FORKABLE_SHARED;

// A program that another instance started does not own the name table. Its open
// and unlink requests go to the host, which resolves the name in the instance
// that opened the file, so both sides see one namespace.
static int forkable_host_names FORKABLE_SHARED;
static char forkable_host_name[FORKABLE_FILE_NAME] FORKABLE_SHARED;
static int forkable_host_open_flags FORKABLE_SHARED;

// A relayed request that found no bytes or no room waits here in arrival order.
// A pipe change wakes one waiter, so two programs that write into the same pipe
// take turns instead of retrying in the same order every round.
#define FORKABLE_RELAY_WAIT_COUNT 16
static int forkable_relay_wait[FORKABLE_RELAY_WAIT_COUNT] FORKABLE_SHARED;
static int forkable_relay_wait_head FORKABLE_SHARED;
static int forkable_relay_wait_length FORKABLE_SHARED;
// The demo reads these two to show that a relayed write really parked and that
// a wake really moved it, instead of the pipe happening to have room.
static int forkable_relay_stalls FORKABLE_SHARED;
static int forkable_relay_wakes FORKABLE_SHARED;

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
static forkable_file_t forkable_files[FORKABLE_FILE_COUNT] FORKABLE_SHARED;
static int forkable_host_write_fd FORKABLE_SHARED;
static int forkable_host_write_token FORKABLE_SHARED;
static const void *forkable_host_write_buffer FORKABLE_SHARED;
static int forkable_host_write_size FORKABLE_SHARED;
static char forkable_host_buffer[FORKABLE_PIPE_SIZE] FORKABLE_SHARED;
static int forkable_host_read_fd FORKABLE_SHARED;
static int forkable_host_read_token FORKABLE_SHARED;
static const void *forkable_host_read_buffer FORKABLE_SHARED;
static int forkable_host_read_size FORKABLE_SHARED;
// The byte offset a remote file request works at. The slot lives in another
// instance, so the offset travels with the request instead of the descriptor.
static int forkable_host_file_offset FORKABLE_SHARED;
static int forkable_relay_valid[FORKABLE_FD_MAX] FORKABLE_SHARED;
static int forkable_relay_token[FORKABLE_FD_MAX] FORKABLE_SHARED;
static int forkable_relay_read_valid[FORKABLE_FD_MAX] FORKABLE_SHARED;
// A relayed read parks in the instance that reads, but the bytes arrive in the
// instance that owns the pipe, which may be two or more execs further up. That
// instance records the token here when a pipe becomes readable or its last
// writer closes, and the host forwards the wake to the instance that waits. The
// registry is one bit per pipe and the outbox holds the tokens recorded since
// the host last drained it, so the host never has to measure the pipe itself.
static unsigned int forkable_host_reader_mask FORKABLE_SHARED;
static int forkable_host_wake_outbox[FORKABLE_PIPE_COUNT] FORKABLE_SHARED;
static int forkable_host_wake_count FORKABLE_SHARED;
static int forkable_exec_current_slot FORKABLE_SHARED = FORKABLE_NO_EXEC;
static forkable_exec_slot_t forkable_exec_slots[FORKABLE_EXEC_SLOT_COUNT]
    FORKABLE_SHARED;
// The largest number of slots that were in use at the same time. The slot limit
// test reads it to show that the process table, not the slot table, is what
// stops the eighth exec.
static int forkable_exec_slot_peak FORKABLE_SHARED;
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

int forkable_kernel_arena_limit(void) { return (int)FORKABLE_ARENA_MAX; }

int forkable_kernel_arena_refused(void) { return forkable_debug_arena_refused; }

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
  if (size > forkable_arena_bytes) {
    forkable_arena_bytes = size;
  }
  if (size > FORKABLE_ARENA_MAX) {
    // The copy stops at the cap. Only the bytes below it belong to this
    // process, and a fork with such a break is refused before it happens.
    forkable_debug_libc_overflow = 1;
    size = FORKABLE_ARENA_MAX;
  }
  unsigned char *heapBase = (unsigned char *)&__heap_base;
  for (unsigned int byte = 0; byte < size; byte++) {
    forkable_arena_saved[slot][byte] = heapBase[byte];
  }
  forkable_arena_saved_size[slot] = size;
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
    // A parent parked on a descriptor request has not asked about this child,
    // so the exit stays in the table as a zombie and the descriptor wake still
    // owns the process. Reaping here would clear a wait the parent never made
    // and hand the result of a later wait a child that is already gone.
    if (!parent->wait_active) {
      return;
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

int forkable_kernel_exec_slot(void) { return forkable_exec_current_slot; }

// The current slot is the last request the kernel handed over. A host that can
// run several programs at once has to look at every used slot, because the
// parent may take another request during a resume that was meant to move bytes.
int forkable_kernel_exec_slot_used(int slot) {
  if (slot < 0 || slot >= FORKABLE_EXEC_SLOT_COUNT) {
    return 0;
  }
  return forkable_exec_slots[slot].used;
}

int forkable_kernel_exec_slot_count(void) {
  return FORKABLE_EXEC_SLOT_COUNT;
}

int forkable_kernel_exec_slot_peak(void) { return forkable_exec_slot_peak; }

const char *forkable_kernel_exec_slot_path(int slot) {
  if (slot < 0 || slot >= FORKABLE_EXEC_SLOT_COUNT ||
      !forkable_exec_slots[slot].used) {
    return 0;
  }
  return forkable_exec_slots[slot].path;
}

int forkable_kernel_exec_slot_argc(int slot) {
  if (slot < 0 || slot >= FORKABLE_EXEC_SLOT_COUNT ||
      !forkable_exec_slots[slot].used) {
    return 0;
  }
  return forkable_exec_slots[slot].argument_count;
}

const char *forkable_kernel_exec_slot_argv(int slot, int index) {
  if (index < 0 || index >= forkable_kernel_exec_slot_argc(slot)) {
    return 0;
  }
  return forkable_exec_slots[slot].argument_storage[index];
}

int forkable_kernel_exec_slot_envc(int slot) {
  if (slot < 0 || slot >= FORKABLE_EXEC_SLOT_COUNT ||
      !forkable_exec_slots[slot].used) {
    return 0;
  }
  return forkable_exec_slots[slot].environment_count;
}

const char *forkable_kernel_exec_slot_env(int slot, int index) {
  if (index < 0 || index >= forkable_kernel_exec_slot_envc(slot)) {
    return 0;
  }
  return forkable_exec_slots[slot].environment_storage[index];
}

int forkable_kernel_exec_slot_fd_count(int slot) {
  if (slot < 0 || slot >= FORKABLE_EXEC_SLOT_COUNT ||
      !forkable_exec_slots[slot].used) {
    return 0;
  }
  return forkable_exec_slots[slot].fd_count;
}

int forkable_kernel_exec_slot_fd(int slot, int index) {
  if (index < 0 || index >= forkable_kernel_exec_slot_fd_count(slot)) {
    return -1;
  }
  return forkable_exec_slots[slot].fd_number[index];
}

int forkable_kernel_exec_slot_fd_mode(int slot, int index) {
  if (index < 0 || index >= forkable_kernel_exec_slot_fd_count(slot)) {
    return 0;
  }
  return forkable_exec_slots[slot].fd_mode[index];
}

int forkable_kernel_exec_slot_fd_token(int slot, int index) {
  if (index < 0 || index >= forkable_kernel_exec_slot_fd_count(slot)) {
    return -1;
  }
  return forkable_exec_slots[slot].fd_token[index];
}

int forkable_kernel_exec_slot_fd_offset(int slot, int index) {
  if (index < 0 || index >= forkable_kernel_exec_slot_fd_count(slot)) {
    return 0;
  }
  return forkable_exec_slots[slot].fd_offset[index];
}

int forkable_kernel_exec_slot_fd_file_size(int slot, int index) {
  if (index < 0 || index >= forkable_kernel_exec_slot_fd_count(slot)) {
    return 0;
  }
  return forkable_exec_slots[slot].fd_file_size[index];
}

// The single slot accessors read the slot the last exec request filled, so a
// host that only ever answers one exec keeps working unchanged.
const char *forkable_kernel_exec_path(void) {
  return forkable_kernel_exec_slot_path(forkable_exec_current_slot);
}

int forkable_kernel_exec_argc(void) {
  return forkable_kernel_exec_slot_argc(forkable_exec_current_slot);
}

const char *forkable_kernel_exec_argv(int index) {
  return forkable_kernel_exec_slot_argv(forkable_exec_current_slot, index);
}

int forkable_kernel_exec_envc(void) {
  return forkable_kernel_exec_slot_envc(forkable_exec_current_slot);
}

const char *forkable_kernel_exec_env(int index) {
  return forkable_kernel_exec_slot_env(forkable_exec_current_slot, index);
}

int forkable_kernel_exec_fd_count(void) {
  return forkable_kernel_exec_slot_fd_count(forkable_exec_current_slot);
}

int forkable_kernel_exec_fd(int index) {
  return forkable_kernel_exec_slot_fd(forkable_exec_current_slot, index);
}

int forkable_kernel_exec_fd_mode(int index) {
  return forkable_kernel_exec_slot_fd_mode(forkable_exec_current_slot, index);
}

int forkable_kernel_exec_fd_token(int index) {
  return forkable_kernel_exec_slot_fd_token(forkable_exec_current_slot, index);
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

// The host answers one exec with the exit code of the program it ran. The slot
// names the request, so the code lands on the process that made it even when
// another request is still out.
void forkable_kernel_complete_exec_slot(int slot, int code) {
  if (slot < 0 || slot >= FORKABLE_EXEC_SLOT_COUNT ||
      !forkable_exec_slots[slot].used) {
    return;
  }
  int index = forkable_exec_slots[slot].process_index;
  forkable_exec_slots[slot].used = 0;
  if (forkable_exec_current_slot == slot) {
    forkable_exec_current_slot = FORKABLE_NO_EXEC;
  }
  if (index < 0 || index >= FORKABLE_MAX_PROCESSES) {
    return;
  }
  close_all_fds(index);
  forkable_processes[index].exit_code = code;
  forkable_processes[index].state = FORKABLE_STATE_EXITED;
  wake_waiting_parent(forkable_processes[index].parent_pid);
}

void forkable_kernel_complete_exec(int code) {
  forkable_kernel_complete_exec_slot(forkable_exec_current_slot, code);
}

// A relayed read parks in the instance that reads, and the bytes arrive in the
// instance that owns the pipe, which may be two or more execs up the chain. The
// owner records the token here, once, when the pipe becomes readable, and the
// host forwards that record to the instances that wait. The bit says a host
// reader is registered for the pipe, so an owner with no such reader pays one
// test per write and nothing else.
static void note_host_readable(int pipe_index) {
  if (pipe_index < 0 || pipe_index >= FORKABLE_PIPE_COUNT) {
    return;
  }
  if ((forkable_host_reader_mask & (1u << pipe_index)) == 0) {
    return;
  }
  for (int index = 0; index < forkable_host_wake_count; index++) {
    if (forkable_host_wake_outbox[index] == pipe_index) {
      return;
    }
  }
  if (forkable_host_wake_count < FORKABLE_PIPE_COUNT) {
    forkable_host_wake_outbox[forkable_host_wake_count++] = pipe_index;
  }
}

void forkable_kernel_register_host_reader(int token) {
  if (token < 0 || token >= FORKABLE_PIPE_COUNT) {
    return;
  }
  forkable_host_reader_mask |= 1u << token;
}

void forkable_kernel_unregister_host_reader(int token) {
  if (token < 0 || token >= FORKABLE_PIPE_COUNT) {
    return;
  }
  forkable_host_reader_mask &= ~(1u << token);
}

int forkable_kernel_host_wake_count(void) { return forkable_host_wake_count; }

int forkable_kernel_host_wake_token(int index) {
  if (index < 0 || index >= forkable_host_wake_count) {
    return -1;
  }
  return forkable_host_wake_outbox[index];
}

void forkable_kernel_host_wake_reset(void) { forkable_host_wake_count = 0; }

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
  process->fd_cloexec[fd] = 0;
  // A relayed descriptor points at a pipe in the other instance, so there is no
  // reference count here to drop. A file descriptor drops the open count of its
  // slot. An unlinked file keeps the slot and its bytes until that count
  // reaches zero, so a descriptor that is still open reads what was written
  // before the unlink.
  if (mode == FORKABLE_FD_RELAY || mode == FORKABLE_FD_RELAY_READ ||
      mode == FORKABLE_FD_FILE_REMOTE) {
    return;
  }
  if (mode == FORKABLE_FD_FILE) {
    int file_index = pipe_index;
    if (file_index < 0 || file_index >= FORKABLE_FILE_COUNT) {
      return;
    }
    forkable_file_t *file = &forkable_files[file_index];
    if (file->open_count > 0) {
      file->open_count--;
    }
    if (!file->used && file->open_count == 0) {
      file->size = 0;
      file->name[0] = 0;
    }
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
  // The last writer closing is the end of the stream, which is the other reason
  // an instance further down can stop waiting on a relayed read.
  if (mode == FORKABLE_FD_WRITE && pipe->writers == 0) {
    note_host_readable(pipe_index);
  }
}

static void close_all_fds(int index) {
  for (int fd = 0; fd < FORKABLE_FD_MAX; fd++) {
    close_fd(index, fd);
  }
}

int forkable_kernel_pipe2(int *fds, int flags);

int forkable_kernel_pipe(int *fds) {
  return forkable_kernel_pipe2(fds, 0);
}

// pipe2 takes the same two descriptors and the open flags that matter here,
// which is a nonblocking pair. The caller pointer is written while this image
// is active.
int forkable_kernel_pipe2(int *fds, int flags) {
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
  int open_flags = flags & FORKABLE_O_NONBLOCK;
  process->fd_flags[read_fd] = open_flags;
  process->fd_flags[write_fd] = open_flags;
  int close_on_exec = (flags & FORKABLE_O_CLOEXEC) != 0;
  process->fd_cloexec[read_fd] = close_on_exec;
  process->fd_cloexec[write_fd] = close_on_exec;
  return 0;
}

// libc owns errno, so an interrupted request reports the failure the way the
// real call does. A module without libc has no symbol and skips the write.
extern int *__errno_location(void) __attribute__((weak));

static int is_modelled_signal(int number);
static int find_process(int pid);

static void report_errno(int value) {
  if (__errno_location != 0) {
    *__errno_location() = value;
  }
}

static int strings_equal(const char *left, const char *right) {
  while (*left != 0 && *left == *right) {
    left++;
    right++;
  }
  return *left == *right;
}

static int find_file_slot(const char *name) {
  for (int index = 0; index < FORKABLE_FILE_COUNT; index++) {
    if (forkable_files[index].used &&
        strings_equal(forkable_files[index].name, name)) {
      return index;
    }
  }
  return -1;
}

static int allocate_file_slot(const char *name) {
  for (int index = 0; index < FORKABLE_FILE_COUNT; index++) {
    // A slot whose name is gone but whose descriptors are still open keeps its
    // bytes, so it is not free for a new name yet.
    if (forkable_files[index].used || forkable_files[index].open_count > 0) {
      continue;
    }
    forkable_files[index].used = 1;
    forkable_files[index].size = 0;
    unsigned int length = 0;
    while (name[length] != 0 && length + 1 < FORKABLE_FILE_NAME) {
      forkable_files[index].name[length] = name[length];
      length++;
    }
    forkable_files[index].name[length] = 0;
    return index;
  }
  return -1;
}

// A descriptor table slot is searched from three, because the standard three
// stay free for a redirect.
static int allocate_descriptor(forkable_process_t *process) {
  for (int fd = 3; fd < FORKABLE_FD_MAX; fd++) {
    if (process->fd_mode[fd] == 0) {
      return fd;
    }
  }
  return -1;
}

// open resolves a name against the instance file table. A read only open needs
// an existing name, a write open creates the slot and truncates it when the
// caller asks. The descriptor starts at offset zero, and the offset follows the
// descriptor through fork and dup2.
static int open_local(forkable_process_t *process, const char *path, int flags) {
  if (path == 0 || path[0] == 0) {
    report_errno(FORKABLE_ENOENT);
    return -1;
  }
  int access = flags & 3;
  int slot = find_file_slot(path);
  if (access == 0) {
    if (slot < 0) {
      report_errno(FORKABLE_ENOENT);
      return -1;
    }
  } else {
    if (slot < 0) {
      slot = allocate_file_slot(path);
      if (slot < 0) {
        report_errno(FORKABLE_ENOENT);
        return -1;
      }
    }
    if ((flags & FORKABLE_O_TRUNC) != 0) {
      forkable_files[slot].size = 0;
    }
  }
  int descriptor = allocate_descriptor(process);
  if (descriptor < 0) {
    return -1;
  }
  process->fd_mode[descriptor] = FORKABLE_FD_FILE;
  process->fd_pipe[descriptor] = slot;
  process->fd_flags[descriptor] = 0;
  process->fd_cloexec[descriptor] = 0;
  process->fd_offset[descriptor] = 0;
  process->fd_file_size[descriptor] = 0;
  forkable_files[slot].open_count++;
  return descriptor;
}

// A file read never blocks, so it completes in the turn that asks for it. The
// offset moves with the copy, and a read at the end of the file reports zero.
static int read_file_bytes(forkable_process_t *process, int fd) {
  forkable_file_t *file = &forkable_files[process->fd_pipe[fd]];
  int offset = process->fd_offset[fd];
  int available = file->size - offset;
  if (available < 0) {
    available = 0;
  }
  int take = process->io_count < available ? process->io_count : available;
  unsigned char *target = (unsigned char *)process->io_buffer;
  for (int byte = 0; byte < take; byte++) {
    target[byte] = file->data[offset + byte];
  }
  process->fd_offset[fd] = offset + take;
  process->io_result = take;
  process->io_mode = FORKABLE_IO_NONE;
  return take;
}

// A file write copies what fits, moves the offset and reports the count. The
// request buffer is small in this demo, so a partial write is the file bound
// and not a space wait.
static int write_file_bytes(forkable_process_t *process, int fd) {
  forkable_file_t *file = &forkable_files[process->fd_pipe[fd]];
  int offset = process->fd_offset[fd];
  int room = FORKABLE_FILE_SIZE - offset;
  if (room < 0) {
    room = 0;
  }
  int take = process->io_count < room ? process->io_count : room;
  const unsigned char *source = (const unsigned char *)process->io_buffer;
  if (take > 0 && offset > file->size) {
    for (int byte = file->size; byte < offset; byte++) {
      file->data[byte] = 0;
    }
    file->size = offset;
  }
  for (int byte = 0; byte < take; byte++) {
    file->data[offset + byte] = source[byte];
  }
  process->fd_offset[fd] = offset + take;
  if (process->fd_offset[fd] > file->size) {
    file->size = process->fd_offset[fd];
  }
  process->io_result = take > 0 ? take : -1;
  process->io_mode = FORKABLE_IO_NONE;
  return take;
}

// lseek moves the descriptor offset inside the file. A seek past the end is
// allowed and leaves the gap to be filled with zeros on the next write, while a
// negative offset or one past the slot is refused. The offset and the result are
// 64 bit because Emscripten declares the libc call that way.
long long forkable_kernel_lseek(int fd, long long offset, int whence) {
  forkable_process_t *process = &forkable_processes[forkable_current];
  if (fd < 0 || fd >= FORKABLE_FD_MAX) {
    return -1;
  }
  // A remote descriptor keeps its offset here and the size the slot carried at
  // exec time, so a seek from the end works without a host round trip. The size
  // only moves with this descriptor's own writes.
  if (process->fd_mode[fd] == FORKABLE_FD_FILE_REMOTE) {
    long long base = 0;
    if (whence == FORKABLE_SEEK_CUR) {
      base = process->fd_offset[fd];
    } else if (whence == FORKABLE_SEEK_END) {
      base = process->fd_file_size[fd];
    } else if (whence != FORKABLE_SEEK_SET) {
      report_errno(FORKABLE_EINVAL);
      return -1;
    }
    long long target = base + offset;
    if (target < 0 || target > FORKABLE_FILE_SIZE) {
      report_errno(FORKABLE_EINVAL);
      return -1;
    }
    process->fd_offset[fd] = (int)target;
    return target;
  }
  if (process->fd_mode[fd] != FORKABLE_FD_FILE) {
    return -1;
  }
  forkable_file_t *file = &forkable_files[process->fd_pipe[fd]];
  long long base = 0;
  if (whence == FORKABLE_SEEK_CUR) {
    base = process->fd_offset[fd];
  } else if (whence == FORKABLE_SEEK_END) {
    base = file->size;
  } else if (whence != FORKABLE_SEEK_SET) {
    report_errno(FORKABLE_EINVAL);
    return -1;
  }
  long long target = base + offset;
  if (target < 0 || target > FORKABLE_FILE_SIZE) {
    report_errno(FORKABLE_EINVAL);
    return -1;
  }
  process->fd_offset[fd] = (int)target;
  return target;
}

// unlink removes the name from the table. A descriptor that is open on the
// slot keeps reading and writing the bytes, and the slot stays allocated until
// the last of them closes, which is what the real call does with an open file.
static int unlink_local(const char *path) {
  if (path == 0 || path[0] == 0) {
    report_errno(FORKABLE_ENOENT);
    return -1;
  }
  int slot = find_file_slot(path);
  if (slot < 0) {
    report_errno(FORKABLE_ENOENT);
    return -1;
  }
  forkable_files[slot].used = 0;
  forkable_files[slot].name[0] = 0;
  if (forkable_files[slot].open_count == 0) {
    forkable_files[slot].size = 0;
  }
  return 0;
}

// The host copies a name into this buffer before it asks the instance that owns
// the table, so a path that lives in a parked image never has to be reachable.
static void copy_host_name(const char *path) {
  unsigned int length = 0;
  if (path != 0) {
    while (path[length] != 0 && length + 1 < FORKABLE_FILE_NAME) {
      forkable_host_name[length] = path[length];
      length++;
    }
  }
  forkable_host_name[length] = 0;
}

// The host switches this on for a program that another instance started. Its
// names are resolved by the host, which owns the table of the instance that
// opened the file.
void forkable_kernel_enable_host_names(int enabled) {
  forkable_host_names = enabled;
}

void forkable_kernel_request_open(const char *path, int flags, int permission) {
  forkable_process_t *process = &forkable_processes[forkable_current];
  process->io_mode = FORKABLE_IO_OPEN;
  process->io_buffer = (void *)path;
  process->io_flags = flags;
  process->io_permission = permission;
}

int forkable_kernel_open_result(void) {
  return forkable_processes[forkable_current].io_result;
}

const char *forkable_kernel_host_name(void) { return forkable_host_name; }

int forkable_kernel_open_flags(void) { return forkable_host_open_flags; }

// The host answers an open with a handle for the slot, or minus one when the
// name is not there and the flags do not allow creating it. The descriptor
// lives here and points at the handle, so every later access is a host call.
void forkable_kernel_open_complete(int token, int size) {
  forkable_process_t *process = &forkable_processes[forkable_current];
  int descriptor = token >= 0 ? allocate_descriptor(process) : -1;
  if (descriptor < 0) {
    process->io_result = -1;
    report_errno(FORKABLE_ENOENT);
  } else {
    process->fd_mode[descriptor] = FORKABLE_FD_FILE_REMOTE;
    process->fd_pipe[descriptor] = token;
    process->fd_flags[descriptor] = 0;
    process->fd_cloexec[descriptor] = 0;
    process->fd_offset[descriptor] = 0;
    process->fd_file_size[descriptor] = size;
    process->io_result = descriptor;
  }
  process->io_mode = FORKABLE_IO_NONE;
  process->state = FORKABLE_STATE_RUNNABLE;
  save_image(forkable_current);
  queue_push(forkable_current);
}

// A name that no ancestor has and that the flags allow creating is created in
// the table of the calling program, so the name belongs to that program and to
// the programs it starts. The slot is in this instance, so the descriptor is
// local and the bytes never cross the host.
void forkable_kernel_open_local_complete(int slot) {
  forkable_process_t *process = &forkable_processes[forkable_current];
  int descriptor = slot >= 0 ? allocate_descriptor(process) : -1;
  if (descriptor < 0) {
    process->io_result = -1;
    report_errno(FORKABLE_ENOENT);
  } else {
    process->fd_mode[descriptor] = FORKABLE_FD_FILE;
    process->fd_pipe[descriptor] = slot;
    process->fd_flags[descriptor] = 0;
    process->fd_cloexec[descriptor] = 0;
    process->fd_offset[descriptor] = 0;
    process->fd_file_size[descriptor] = 0;
    forkable_files[slot].open_count++;
    process->io_result = descriptor;
  }
  process->io_mode = FORKABLE_IO_NONE;
  process->state = FORKABLE_STATE_RUNNABLE;
  save_image(forkable_current);
  queue_push(forkable_current);
}

void forkable_kernel_request_unlink(const char *path) {
  forkable_process_t *process = &forkable_processes[forkable_current];
  process->io_mode = FORKABLE_IO_UNLINK;
  process->io_buffer = (void *)path;
}

int forkable_kernel_unlink_result(void) {
  return forkable_processes[forkable_current].io_result;
}

void forkable_kernel_unlink_complete(int result) {
  forkable_process_t *process = &forkable_processes[forkable_current];
  process->io_result = result;
  if (result < 0) {
    report_errno(FORKABLE_ENOENT);
  }
  process->io_mode = FORKABLE_IO_NONE;
  process->state = FORKABLE_STATE_RUNNABLE;
  save_image(forkable_current);
  queue_push(forkable_current);
}

// The host calls these on the instance that owns the table, with the name
// already copied into the shared buffer. They return a slot or minus one and
// never touch the state of the process that is running there.
int forkable_kernel_host_file_open(int flags, int permission) {
  (void)permission;
  int access = flags & 3;
  int slot = find_file_slot(forkable_host_name);
  if (access == 0) {
    return slot;
  }
  if (slot < 0) {
    slot = allocate_file_slot(forkable_host_name);
    if (slot < 0) {
      return -1;
    }
  }
  if ((flags & FORKABLE_O_TRUNC) != 0) {
    forkable_files[slot].size = 0;
  }
  return slot;
}

int forkable_kernel_host_file_unlink(void) {
  int slot = find_file_slot(forkable_host_name);
  if (slot < 0) {
    return -1;
  }
  forkable_files[slot].used = 0;
  forkable_files[slot].name[0] = 0;
  if (forkable_files[slot].open_count == 0) {
    forkable_files[slot].size = 0;
  }
  return 0;
}

// The host walks the chain of ancestors with this, so a name stays visible to
// the programs below the one that created it and to nothing else.
int forkable_kernel_host_file_find(void) {
  return find_file_slot(forkable_host_name);
}

int forkable_kernel_host_file_size(int slot) {
  if (slot < 0 || slot >= FORKABLE_FILE_COUNT) {
    return 0;
  }
  return forkable_files[slot].size;
}

// The host calls these on the instance that opened the file. A nested program
// cannot read the slot, so every byte it asks for comes through here.
int forkable_kernel_host_file_read(int slot, int offset, int size) {
  if (slot < 0 || slot >= FORKABLE_FILE_COUNT) {
    return 0;
  }
  forkable_file_t *file = &forkable_files[slot];
  if (!file->used && file->open_count == 0) {
    return 0;
  }
  if (offset < 0 || offset >= file->size) {
    return 0;
  }
  int take = file->size - offset;
  if (size < take) {
    take = size;
  }
  if (take > FORKABLE_PIPE_SIZE) {
    take = FORKABLE_PIPE_SIZE;
  }
  for (int byte = 0; byte < take; byte++) {
    forkable_host_buffer[byte] = (char)file->data[offset + byte];
  }
  return take;
}

int forkable_kernel_host_file_write(int slot, int offset, int size) {
  if (slot < 0 || slot >= FORKABLE_FILE_COUNT) {
    return 0;
  }
  forkable_file_t *file = &forkable_files[slot];
  if (!file->used && file->open_count == 0) {
    return 0;
  }
  if (offset < 0 || offset > FORKABLE_FILE_SIZE) {
    return 0;
  }
  // The bytes arrive in the staging buffer, so only what fits there counts.
  if (size > FORKABLE_PIPE_SIZE) {
    size = FORKABLE_PIPE_SIZE;
  }
  int take = FORKABLE_FILE_SIZE - offset;
  if (size < take) {
    take = size;
  }
  if (take < 0) {
    take = 0;
  }
  if (take > 0 && offset > file->size) {
    for (int byte = file->size; byte < offset; byte++) {
      file->data[byte] = 0;
    }
    file->size = offset;
  }
  for (int byte = 0; byte < take; byte++) {
    file->data[offset + byte] = (unsigned char)forkable_host_buffer[byte];
  }
  if (offset + take > file->size) {
    file->size = offset + take;
  }
  return take;
}

// The host holds one reference for every descriptor it handed to a nested
// program and drops it when that program finishes, so an unlinked slot lives
// until the nested session is over.
int forkable_kernel_host_file_hold(int slot, int delta) {
  if (slot < 0 || slot >= FORKABLE_FILE_COUNT) {
    return -1;
  }
  forkable_file_t *file = &forkable_files[slot];
  file->open_count += delta;
  if (file->open_count < 0) {
    file->open_count = 0;
  }
  if (!file->used && file->open_count == 0) {
    file->size = 0;
    file->name[0] = 0;
  }
  return file->open_count;
}

// A sigset_t is a bit array whose first word holds the low signals, which is
// where the four modelled numbers live. The kernel reads and writes that word
// through memcpy, so it does not depend on the struct layout or its alignment.
static unsigned int read_signal_set(const void *set) {
  unsigned int word = 0;
  memcpy(&word, set, sizeof word);
  // A sigset_t bit is numbered from one, a kernel bit from zero.
  return (word << 1) & FORKABLE_SIGNAL_MASK;
}

static void write_signal_set(void *set, unsigned int value) {
  unsigned int word = (value >> 1) & (FORKABLE_SIGNAL_MASK >> 1);
  memset(set, 0, sizeof(sigset_t));
  memcpy(set, &word, sizeof word);
}

// sigaction fills the same table as signal. The handler mask is kept next to
// the handler so a call blocks the signal itself plus the mask while it runs.
int forkable_kernel_sigaction(int number, const void *action, void *previous) {
  forkable_process_t *process = &forkable_processes[forkable_current];
  if (!is_modelled_signal(number)) {
    return -1;
  }
  if (previous != 0) {
    struct sigaction *old = (struct sigaction *)previous;
    old->sa_handler = (void (*)(int))process->signal_handler[number];
    old->sa_flags = process->signal_flags[number];
    old->sa_restorer = 0;
    write_signal_set(&old->sa_mask, process->signal_handler_mask[number]);
  }
  if (action != 0) {
    const struct sigaction *source = (const struct sigaction *)action;
    process->signal_handler[number] = (void *)source->sa_handler;
    process->signal_handler_mask[number] =
        read_signal_set(&source->sa_mask);
    process->signal_flags[number] = source->sa_flags;
  }
  return 0;
}

// sigsuspend swaps the mask and parks until a signal arrives. The request
// records the mask to restore, and the turn that delivers the handler puts the
// old mask back.
void forkable_kernel_request_sigsuspend(const void *mask) {
  forkable_process_t *process = &forkable_processes[forkable_current];
  process->signal_saved_blocked = process->signal_blocked;
  process->signal_blocked = mask != 0 ? read_signal_set(mask) : 0;
  process->io_mode = FORKABLE_IO_SUSPEND;
  process->io_result = -1;
}

int forkable_kernel_sigsuspend_result(void) {
  return forkable_processes[forkable_current].io_result;
}

// Only the low sixteen bits of the set matter, because only four signals are
// modelled. Reading the mask with the compiler layout keeps the caller's
// sigset_t untouched.
int forkable_kernel_sigprocmask(int how, const void *set, void *previous) {
  forkable_process_t *process = &forkable_processes[forkable_current];
  if (previous != 0) {
    write_signal_set(previous, process->signal_blocked);
  }
  if (set != 0) {
    unsigned int incoming = read_signal_set(set);
    if (how == FORKABLE_SIG_BLOCK) {
      process->signal_blocked |= incoming;
    } else if (how == FORKABLE_SIG_UNBLOCK) {
      process->signal_blocked &= ~incoming;
    } else if (how == FORKABLE_SIG_SETMASK) {
      process->signal_blocked = incoming;
    } else {
      return -1;
    }
  }
  return 0;
}

// The default action of the modelled signals ends the process with the shell
// convention of 128 plus the signal number. The descriptor table is released so
// the other end of a pipe sees the end of the stream.
static void end_process_with_signal(int index, int number) {
  forkable_process_t *process = &forkable_processes[index];
  process->io_mode = FORKABLE_IO_NONE;
  process->wait_active = 0;
  process->exit_code = 128 + number;
  close_all_fds(index);
  process->state = FORKABLE_STATE_EXITED;
  wake_waiting_parent(process->parent_pid);
}

static int is_modelled_signal(int number) {
  return number == FORKABLE_SIGUSR1 || number == FORKABLE_SIGUSR2 ||
         number == FORKABLE_SIGPIPE || number == FORKABLE_SIGTERM;
}

// Four signals share one table. A null handler is the default action, the
// Emscripten SIG_IGN value is the ignored form and anything else is a function
// the kernel calls at a turn boundary.
void *forkable_kernel_signal(int number, void *handler) {
  forkable_process_t *process = &forkable_processes[forkable_current];
  if (!is_modelled_signal(number)) {
    return (void *)0;
  }
  void *previous = process->signal_handler[number];
  process->signal_handler[number] = handler;
  return previous;
}

// A signal is recorded and delivered at a turn of the target, because a handler
// only makes sense in the target image. An ignored signal changes nothing. A
// blocked process and a process parked on a host request are both made runnable
// so the delivery happens soon; the parked request keeps its state, so the
// delivery interrupts it.
static void send_signal(int index, int number) {
  forkable_process_t *target = &forkable_processes[index];
  if (target->signal_handler[number] == (void *)FORKABLE_SIG_IGN) {
    return;
  }
  target->signal_pending |= 1u << number;
  if (target->state == FORKABLE_STATE_EXITED ||
      target->state == FORKABLE_STATE_FREE) {
    return;
  }
  if (target->state == FORKABLE_STATE_BLOCKED ||
      target->state == FORKABLE_STATE_IO) {
    target->state = FORKABLE_STATE_RUNNABLE;
    queue_push(index);
  }
}

// A signal that reaches a process in another instance is carried by the host.
// The closed instance table has no slot for it, so the target only exists in
// the remote module, which delivers it against its own pid table.
int forkable_kernel_deliver_signal(int pid, int number) {
  if (!is_modelled_signal(number)) {
    return -1;
  }
  int index = find_process(pid);
  if (index < 0) {
    return -1;
  }
  send_signal(index, number);
  return 0;
}

static int find_process(int pid);

// kill reports whether the target exists. The delivery is deferred, so the
// caller sees 0 as soon as the signal is accepted.
int forkable_kernel_kill(int pid, int number) {
  if (number == 0) {
    return find_process(pid) >= 0 ? 0 : -1;
  }
  if (!is_modelled_signal(number)) {
    return -1;
  }
  int index = find_process(pid);
  if (index < 0) {
    return -1;
  }
  // An exec'd process lives in the other instance, which has its own table.
  if (forkable_processes[index].state == FORKABLE_STATE_EXEC) {
    forkable_remote_signal_pending = 1;
    forkable_remote_signal_pid = pid;
    forkable_remote_signal_number = number;
    return 0;
  }
  send_signal(index, number);
  return 0;
}

int forkable_kernel_remote_signal_pid(void) { return forkable_remote_signal_pid; }

int forkable_kernel_remote_signal_number(void) {
  return forkable_remote_signal_number;
}

int forkable_kernel_raise(int number) {
  return forkable_kernel_kill(forkable_processes[forkable_current].pid, number);
}

// The pending mask is delivered at a safe point, before a frame is resumed or
// right after it returns to the kernel. A handler runs in the target image. A
// request the process was parked on reports minus one, the same way an
// interrupted blocking call does.
// A masked signal stays pending, so the process keeps it until sigprocmask
// unblocks it. Only the deliverable bits are taken out of the mask here.
static unsigned int deliverable_signals(int index) {
  forkable_process_t *process = &forkable_processes[index];
  return process->signal_pending & ~process->signal_blocked;
}

static int deliver_pending_signals(int index) {
  forkable_process_t *process = &forkable_processes[index];
  unsigned int deliverable = deliverable_signals(index);
  if (deliverable == 0) {
    return 1;
  }
  process->signal_pending &= process->signal_blocked;
  int restart = 1;
  int delivered = 0;
  for (int number = 0; number < FORKABLE_SIGNAL_SLOTS; number++) {
    if ((deliverable & (1u << number)) == 0) {
      continue;
    }
    void *handler = process->signal_handler[number];
    if (handler == (void *)FORKABLE_SIG_IGN) {
      continue;
    }
    if (handler == (void *)FORKABLE_SIG_DFL) {
      end_process_with_signal(index, number);
      return 0;
    }
    // The running handler blocks its own signal and the mask from sigaction.
    unsigned int saved = process->signal_blocked;
    process->signal_blocked |= (1u << number) |
                               process->signal_handler_mask[number];
    ((void (*)(int))handler)(number);
    process->signal_blocked = saved;
    delivered = 1;
    if ((process->signal_flags[number] & FORKABLE_SA_RESTART) == 0) {
      restart = 0;
    }
  }
  if (!delivered) {
    return 1;
  }
  // sigsuspend never restarts. It returns as soon as a handler runs, with the
  // mask the caller had before the call.
  if (process->io_mode == FORKABLE_IO_SUSPEND) {
    process->signal_blocked = process->signal_saved_blocked;
    process->io_result = -1;
    process->io_mode = FORKABLE_IO_NONE;
    report_errno(FORKABLE_EINTR);
    return 1;
  }
  // With SA_RESTART the request stays parked, so the next turn reissues it
  // against the current descriptor or child state.
  if (restart) {
    return 1;
  }
  // The interrupted request reports the same failure a real kernel gives.
  if (process->io_mode != FORKABLE_IO_NONE) {
    // A write that moved part of the buffer reports the count it moved, the way
    // an interrupted blocking write does.
    process->io_result = process->io_mode == FORKABLE_IO_WRITE &&
                                 process->io_offset > 0
                             ? process->io_offset
                             : -1;
    process->io_mode = FORKABLE_IO_NONE;
    report_errno(FORKABLE_EINTR);
  }
  if (process->wait_active) {
    process->wait_result = -1;
    process->wait_active = 0;
    report_errno(FORKABLE_EINTR);
  }
  return process->state == FORKABLE_STATE_EXITED ? 0 : 1;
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
  process->fd_offset[newfd] = process->fd_offset[oldfd];
  process->fd_file_size[newfd] = process->fd_file_size[oldfd];
  // A duplicated descriptor never carries the close on exec flag.
  process->fd_cloexec[newfd] = 0;
  // A file descriptor is a second holder of the same file slot, so an unlink
  // keeps the bytes until both of them close.
  if (process->fd_mode[newfd] == FORKABLE_FD_FILE) {
    int file_index = process->fd_pipe[newfd];
    if (file_index >= 0 && file_index < FORKABLE_FILE_COUNT) {
      forkable_files[file_index].open_count++;
    }
  }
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
  process->io_offset = 0;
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
  process->io_offset = 0;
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
  int fd = process->io_fd;
  int blocking = (fd < 0 || fd >= FORKABLE_FD_MAX) ||
                 (process->fd_flags[fd] & FORKABLE_O_NONBLOCK) == 0;
  if (count > 0) {
    process->io_offset += count;
  }
  // A host that took part of the buffer leaves the request open, so the next
  // turn hands it the rest instead of the bytes it already has. A host that took
  // nothing parks a blocking request until the host reports room with
  // `forkable_kernel_wake_writer`, so the call never reports a zero length
  // write. A nonblocking request ends with the count that landed.
  // Only a blocking request stays open. A nonblocking one reports what landed,
  // and a request that moved nothing reports the usual error.
  if (blocking && process->io_offset < process->io_count) {
    if (count > 0) {
      process->state = FORKABLE_STATE_RUNNABLE;
      queue_push(forkable_current);
    } else {
      process->state = FORKABLE_STATE_BLOCKED;
      if (fd >= 0 && fd < FORKABLE_FD_MAX &&
          process->fd_mode[fd] == FORKABLE_FD_RELAY) {
        relay_wait_push(forkable_current);
      }
    }
    return;
  }
  if (!blocking && count == 0 && process->io_offset == 0) {
    process->io_result = -1;
    report_errno(FORKABLE_EAGAIN);
    process->io_mode = FORKABLE_IO_NONE;
    process->state = FORKABLE_STATE_RUNNABLE;
    queue_push(forkable_current);
    return;
  }
  process->io_result = process->io_offset;
  process->io_mode = FORKABLE_IO_NONE;
  process->state = FORKABLE_STATE_RUNNABLE;
  queue_push(forkable_current);
}

char *forkable_kernel_host_buffer(void) { return forkable_host_buffer; }

// A relayed write that found no room waits in arrival order, so the wake below
// can hand the room to the process that asked first.
static void relay_wait_push(int index) {
  // A process that left the blocked state for another reason is dropped here,
  // so a dead entry never takes a place in the queue.
  int kept = 0;
  for (int offset = 0; offset < forkable_relay_wait_length; offset++) {
    int position =
        (forkable_relay_wait_head + offset) % FORKABLE_RELAY_WAIT_COUNT;
    int waiting = forkable_relay_wait[position];
    if (forkable_processes[waiting].state != FORKABLE_STATE_BLOCKED) {
      continue;
    }
    int target = (forkable_relay_wait_head + kept) % FORKABLE_RELAY_WAIT_COUNT;
    forkable_relay_wait[target] = waiting;
    kept++;
  }
  forkable_relay_wait_length = kept;
  if (forkable_relay_wait_length >= FORKABLE_RELAY_WAIT_COUNT) {
    return;
  }
  int position =
      (forkable_relay_wait_head + forkable_relay_wait_length) %
      FORKABLE_RELAY_WAIT_COUNT;
  forkable_relay_wait[position] = index;
  forkable_relay_wait_length++;
  forkable_relay_stalls++;
}

// One waiter per call, the oldest one that matches the token. The host calls
// again after it moves more bytes, so a pipe that frees in parts feeds the
// waiters in the order they arrived.
static int relay_wait_wake(int token, int io_mode, int fd_mode) {
  for (int offset = 0; offset < forkable_relay_wait_length; offset++) {
    int position =
        (forkable_relay_wait_head + offset) % FORKABLE_RELAY_WAIT_COUNT;
    int index = forkable_relay_wait[position];
    forkable_process_t *process = &forkable_processes[index];
    if (process->state != FORKABLE_STATE_BLOCKED ||
        process->io_mode != io_mode) {
      continue;
    }
    int fd = process->io_fd;
    if (fd < 0 || fd >= FORKABLE_FD_MAX || process->fd_mode[fd] != fd_mode ||
        process->fd_pipe[fd] != token) {
      continue;
    }
    for (int shift = offset; shift + 1 < forkable_relay_wait_length; shift++) {
      int from =
          (forkable_relay_wait_head + shift + 1) % FORKABLE_RELAY_WAIT_COUNT;
      int to = (forkable_relay_wait_head + shift) % FORKABLE_RELAY_WAIT_COUNT;
      forkable_relay_wait[to] = forkable_relay_wait[from];
    }
    forkable_relay_wait_length--;
    process->state = FORKABLE_STATE_RUNNABLE;
    queue_push(index);
    forkable_relay_wakes++;
    return 1;
  }
  return 0;
}

// The host calls this after it freed room in a pipe, so a process parked on a
// relayed write can ask again.
static int wake_parked_writer(int token) {
  return relay_wait_wake(token, FORKABLE_IO_WRITE, FORKABLE_FD_RELAY);
}

int forkable_kernel_wake_writer(int token) {
  return wake_parked_writer(token);
}

int forkable_kernel_host_capacity(void) { return FORKABLE_PIPE_SIZE; }

// How much room a pipe has right now. The host asks before it wakes a parked
// relayed writer, so a wake always has something to hand over.
int forkable_kernel_pipe_space(int token) {
  if (token < 0 || token >= FORKABLE_PIPE_COUNT || !forkable_pipes[token].used) {
    return -1;
  }
  return FORKABLE_PIPE_SIZE - forkable_pipes[token].count;
}

// How many bytes a pipe holds and how many writers it has left. The host uses
// both before it wakes a parked relayed reader, because an empty pipe with no
// writer is the end of the stream and has to wake the reader too.
int forkable_kernel_pipe_bytes(int token) {
  if (token < 0 || token >= FORKABLE_PIPE_COUNT || !forkable_pipes[token].used) {
    return -1;
  }
  return forkable_pipes[token].count;
}

int forkable_kernel_pipe_writers(int token) {
  if (token < 0 || token >= FORKABLE_PIPE_COUNT || !forkable_pipes[token].used) {
    return -1;
  }
  return forkable_pipes[token].writers;
}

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
  if (size > 0) {
    note_host_readable(token);
  }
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
  // A file is always ready, because the bytes sit in the instance arena. A
  // remote file is ready too, and the host answers the request.
  if (mode == FORKABLE_FD_FILE || mode == FORKABLE_FD_FILE_REMOTE) {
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
  if (mode == FORKABLE_FD_FILE || mode == FORKABLE_FD_FILE_REMOTE) {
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
  if (command == FORKABLE_F_GETFD) {
    return process->fd_cloexec[fd] ? FORKABLE_FD_CLOEXEC : 0;
  }
  if (command == FORKABLE_F_SETFD) {
    process->fd_cloexec[fd] = (argument & FORKABLE_FD_CLOEXEC) != 0;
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
  int fd = process->io_fd;
  int blocking = (fd < 0 || fd >= FORKABLE_FD_MAX) ||
                 (process->fd_flags[fd] & FORKABLE_O_NONBLOCK) == 0;
  // A negative count means the host had nothing to hand over. A blocking read
  // parks until the host reports bytes with `forkable_kernel_wake_reader`, and a
  // nonblocking one returns the usual error. A read that already has part of the
  // request behind it returns that part instead of parking.
  if (count < 0) {
    if (blocking && process->io_offset == 0) {
      process->state = FORKABLE_STATE_BLOCKED;
      if (fd >= 0 && fd < FORKABLE_FD_MAX &&
          process->fd_mode[fd] == FORKABLE_FD_RELAY_READ) {
        relay_wait_push(forkable_current);
      }
      return;
    }
    if (process->io_offset > 0) {
      process->io_result = process->io_offset;
      process->io_mode = FORKABLE_IO_NONE;
      process->state = FORKABLE_STATE_RUNNABLE;
      save_image(forkable_current);
      queue_push(forkable_current);
      return;
    }
    process->io_result = -1;
    report_errno(FORKABLE_EAGAIN);
    process->io_mode = FORKABLE_IO_NONE;
    process->state = FORKABLE_STATE_RUNNABLE;
    queue_push(forkable_current);
    return;
  }
  process->io_offset += count;
  // A blocking read fills the whole request, so a partial answer leaves it open
  // and the next turn asks for the bytes that are still missing. An end of
  // stream and a nonblocking read both return what has arrived.
  if (count > 0 && process->io_offset < process->io_count && blocking) {
    // The bytes the host wrote into the live image need a saved copy even while
    // the request stays open.
    save_image(forkable_current);
    process->state = FORKABLE_STATE_RUNNABLE;
    queue_push(forkable_current);
    return;
  }
  process->io_result = process->io_offset;
  process->io_mode = FORKABLE_IO_NONE;
  process->state = FORKABLE_STATE_RUNNABLE;
  // The host wrote the bytes into the live image, so they need a saved copy.
  save_image(forkable_current);
  queue_push(forkable_current);
}

int forkable_kernel_file_read_offset(void) { return forkable_host_file_offset; }

int forkable_kernel_file_write_offset(void) { return forkable_host_file_offset; }

// A remote file answer ends the call in one step. The bytes are already in the
// image, so only the descriptor offset and the result move.
void forkable_kernel_file_read_complete(int count) {
  forkable_process_t *process = &forkable_processes[forkable_current];
  int fd = process->io_fd;
  if (fd >= 0 && fd < FORKABLE_FD_MAX && count > 0) {
    process->fd_offset[fd] += count;
  }
  process->io_result = count;
  process->io_mode = FORKABLE_IO_NONE;
  process->state = FORKABLE_STATE_RUNNABLE;
  save_image(forkable_current);
  queue_push(forkable_current);
}

void forkable_kernel_file_write_complete(int count) {
  forkable_process_t *process = &forkable_processes[forkable_current];
  int fd = process->io_fd;
  if (fd >= 0 && fd < FORKABLE_FD_MAX && count > 0) {
    process->fd_offset[fd] += count;
    if (process->fd_offset[fd] > process->fd_file_size[fd]) {
      process->fd_file_size[fd] = process->fd_offset[fd];
    }
  }
  process->io_result = count;
  process->io_mode = FORKABLE_IO_NONE;
  process->state = FORKABLE_STATE_RUNNABLE;
  save_image(forkable_current);
  queue_push(forkable_current);
}

// The host calls this after it put bytes into a pipe, so a process parked on a
// relayed read can ask again.
static int wake_parked_reader(int token) {
  return relay_wait_wake(token, FORKABLE_IO_READ, FORKABLE_FD_RELAY_READ);
}

int forkable_kernel_wake_reader(int token) {
  return wake_parked_reader(token);
}

int forkable_kernel_relay_stalls(void) { return forkable_relay_stalls; }

int forkable_kernel_relay_wakes(void) { return forkable_relay_wakes; }

void forkable_kernel_attach_file_remote(int fd, int token, int offset, int size) {
  forkable_process_t *process = &forkable_processes[forkable_current];
  if (fd < 0 || fd >= FORKABLE_FD_MAX) {
    return;
  }
  process->fd_mode[fd] = FORKABLE_FD_FILE_REMOTE;
  process->fd_pipe[fd] = token;
  process->fd_offset[fd] = offset;
  process->fd_file_size[fd] = size;
  process->fd_flags[fd] = 0;
  process->fd_cloexec[fd] = 0;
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

// An exec closes every descriptor that carries the close on exec flag. The
// pipe reference count drops with it, so the other end can reach the end of the
// stream instead of waiting for a writer that no process holds.
static void close_cloexec_descriptors(int index) {
  for (int fd = 0; fd < FORKABLE_FD_MAX; fd++) {
    if (forkable_processes[index].fd_mode[fd] == 0 ||
        !forkable_processes[index].fd_cloexec[fd]) {
      continue;
    }
    close_fd(index, fd);
  }
}

static int allocate_exec_slot(void) {
  for (int slot = 0; slot < FORKABLE_EXEC_SLOT_COUNT; slot++) {
    if (!forkable_exec_slots[slot].used) {
      return slot;
    }
  }
  return -1;
}

// The request buffers are staging space that the next exec overwrites, so the
// slot takes a copy before the turn hands control to the host. The pointer
// arrays are rebuilt from the offsets, because the copy lives at another
// address in the same shared section.
static void fill_exec_slot(int slot, int index) {
  forkable_exec_slot_t *entry = &forkable_exec_slots[slot];
  entry->process_index = index;
  entry->argument_count = forkable_exec_argument_count;
  entry->environment_count = forkable_exec_environment_count;
  unsigned int length = 0;
  while (forkable_exec_path_buffer[length] != 0 &&
         length + 1 < FORKABLE_PATH_MAX) {
    entry->path[length] = forkable_exec_path_buffer[length];
    length++;
  }
  entry->path[length] = 0;
  for (unsigned int byte = 0; byte < FORKABLE_ARGUMENT_MAX; byte++) {
    entry->argument_block[byte] = forkable_exec_argument_block[byte];
  }
  for (int position = 0; position < entry->argument_count; position++) {
    entry->argument_storage[position] =
        entry->argument_block + (forkable_exec_argument_storage[position] -
                                 forkable_exec_argument_block);
  }
  for (int position = 0; position < entry->environment_count; position++) {
    entry->environment_storage[position] =
        entry->argument_block + (forkable_exec_environment_storage[position] -
                                 forkable_exec_argument_block);
  }
}

static void export_exec_descriptors(int index, int slot) {
  forkable_process_t *process = &forkable_processes[index];
  forkable_exec_slot_t *entry = &forkable_exec_slots[slot];
  entry->fd_count = 0;
  for (int fd = 0; fd < FORKABLE_FD_MAX; fd++) {
    int mode = process->fd_mode[fd];
    // A relay end goes to the host as well. A program that execs a program
    // hands the nested one the same pipe its own parent gave it, and the host
    // resolves the relay to the instance that owns the pipe.
    if (mode != FORKABLE_FD_READ && mode != FORKABLE_FD_WRITE &&
        mode != FORKABLE_FD_RELAY && mode != FORKABLE_FD_RELAY_READ &&
        mode != FORKABLE_FD_FILE && mode != FORKABLE_FD_FILE_REMOTE) {
      continue;
    }
    if (process->fd_cloexec[fd]) {
      close_fd(index, fd);
      continue;
    }
    entry->fd_number[entry->fd_count] = fd;
    entry->fd_mode[entry->fd_count] = mode;
    entry->fd_token[entry->fd_count] = process->fd_pipe[fd];
    entry->fd_offset[entry->fd_count] = process->fd_offset[fd];
    // A local file reports the size of the slot, so a nested program can seek
    // from the end even though it cannot read the slot. A remote descriptor
    // passes on the size it already learned.
    if (mode == FORKABLE_FD_FILE) {
      int file_index = process->fd_pipe[fd];
      entry->fd_file_size[entry->fd_count] =
          file_index >= 0 && file_index < FORKABLE_FILE_COUNT
              ? forkable_files[file_index].size
              : 0;
    } else {
      entry->fd_file_size[entry->fd_count] = process->fd_file_size[fd];
    }
    entry->fd_count++;
  }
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
  // An interrupted or nonblocking wait has no child status, so the caller
  // variable stays untouched, which is what waitpid promises.
  if (status != 0 && forkable_processes[forkable_current].wait_result > 0) {
    *status = forkable_processes[forkable_current].wait_status;
  }
}

// The queue is a plain array with a head and a tail. A run that always has a
// runnable process never drains it, so the tail would walk to the end of the
// array and every later push would be dropped even though the queue is almost
// empty. The live entries move to the front when the tail reaches the end, and
// the run only loses a push when all 64 slots really hold a waiting process,
// which the eight process table cannot produce.
static void queue_push(int index) {
  if (forkable_queue_tail >= FORKABLE_QUEUE_SIZE) {
    int live = forkable_queue_tail - forkable_queue_head;
    for (int slot = 0; slot < live; slot++) {
      forkable_queue[slot] = forkable_queue[forkable_queue_head + slot];
    }
    forkable_queue_head = 0;
    forkable_queue_tail = live;
  }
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
  int ramp_fd_cloexec[FORKABLE_FD_MAX];
  int ramp_fd_offset[FORKABLE_FD_MAX];
  int ramp_fd_file_size[FORKABLE_FD_MAX];
  for (int fd = 0; fd < FORKABLE_FD_MAX; fd++) {
    ramp_fd_mode[fd] = forkable_processes[0].fd_mode[fd];
    ramp_fd_pipe[fd] = forkable_processes[0].fd_pipe[fd];
    ramp_fd_flags[fd] = forkable_processes[0].fd_flags[fd];
    ramp_fd_cloexec[fd] = forkable_processes[0].fd_cloexec[fd];
    ramp_fd_offset[fd] = forkable_processes[0].fd_offset[fd];
    ramp_fd_file_size[fd] = forkable_processes[0].fd_file_size[fd];
  }
  // The ramp can park on a read or a write before this call, because a program
  // whose first call is one of them suspends there. The request belongs to
  // process zero and lives in the shared table, so it has to survive the reset
  // the same way the ramp descriptor table does. A program that starts with a
  // program stage would otherwise lose its first write.
  int ramp_io_mode = forkable_processes[0].io_mode;
  int ramp_io_fd = forkable_processes[0].io_fd;
  void *ramp_io_buffer = forkable_processes[0].io_buffer;
  int ramp_io_count = forkable_processes[0].io_count;
  int ramp_io_offset = forkable_processes[0].io_offset;
  int ramp_io_result = forkable_processes[0].io_result;
  int ramp_io_timeout = forkable_processes[0].io_timeout;
  void *ramp_io_read_set = forkable_processes[0].io_read_set;
  void *ramp_io_write_set = forkable_processes[0].io_write_set;
  void *ramp_io_except_set = forkable_processes[0].io_except_set;
  void *ramp_io_timeout_pointer = forkable_processes[0].io_timeout_pointer;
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
    forkable_processes[index].signal_pending = 0;
    forkable_processes[index].signal_blocked = 0;
    for (int number = 0; number < FORKABLE_SIGNAL_SLOTS; number++) {
      forkable_processes[index].signal_handler[number] = (void *)FORKABLE_SIG_DFL;
      forkable_processes[index].signal_handler_mask[number] = 0;
      forkable_processes[index].signal_flags[number] = 0;
    }
    forkable_processes[index].signal_saved_blocked = 0;
    for (int fd = 0; fd < FORKABLE_FD_MAX; fd++) {
      forkable_processes[index].fd_mode[fd] = 0;
      forkable_processes[index].fd_pipe[fd] = 0;
      forkable_processes[index].fd_flags[fd] = 0;
      forkable_processes[index].fd_cloexec[fd] = 0;
      forkable_processes[index].fd_offset[fd] = 0;
      forkable_processes[index].fd_file_size[fd] = 0;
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
    forkable_processes[0].fd_cloexec[fd] = ramp_fd_cloexec[fd];
    forkable_processes[0].fd_offset[fd] = ramp_fd_offset[fd];
    forkable_processes[0].fd_file_size[fd] = ramp_fd_file_size[fd];
  }
  if (ramp_io_mode != FORKABLE_IO_NONE) {
    forkable_processes[0].io_mode = ramp_io_mode;
    forkable_processes[0].io_fd = ramp_io_fd;
    forkable_processes[0].io_buffer = ramp_io_buffer;
    forkable_processes[0].io_count = ramp_io_count;
    forkable_processes[0].io_offset = ramp_io_offset;
    forkable_processes[0].io_result = ramp_io_result;
    forkable_processes[0].io_timeout = ramp_io_timeout;
    forkable_processes[0].io_read_set = ramp_io_read_set;
    forkable_processes[0].io_write_set = ramp_io_write_set;
    forkable_processes[0].io_except_set = ramp_io_except_set;
    forkable_processes[0].io_timeout_pointer = ramp_io_timeout_pointer;
  }
  forkable_queue_head = 0;
  forkable_queue_tail = 0;
  forkable_relay_wait_head = 0;
  forkable_relay_wait_length = 0;
  forkable_relay_stalls = 0;
  forkable_relay_wakes = 0;
  forkable_host_reader_mask = 0;
  forkable_host_wake_count = 0;
  forkable_next_pid = 2;
  forkable_current = 0;
  forkable_exec_current_slot = FORKABLE_NO_EXEC;
  forkable_exec_slot_peak = 0;
  for (int slot = 0; slot < FORKABLE_EXEC_SLOT_COUNT; slot++) {
    forkable_exec_slots[slot].used = 0;
  }
  forkable_debug_waits = 0;
  forkable_debug_arena_refused = 0;
  forkable_remote_signal_pending = 0;
  forkable_remote_signal_pid = 0;
  forkable_remote_signal_number = 0;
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
  forkable_turn_budget = -1;
  return drive_turns();
}

// One answer from the host carries two signals and a wake mask per direction, so
// a single answer reaches two processes and every pipe of the instance. It is
// used both inside a turn and after a run ends with every process parked, so a
// host that answers a blocked run can move it without another call.
static void apply_poll_answer(long long polled) {
  if (polled == 0) {
    return;
  }
  for (int slot = 0; slot < 2; slot++) {
    int number = (int)((polled >> (slot * 16)) & 0xff);
    int target = (int)((polled >> (slot * 16 + 8)) & 0xff);
    if (number != 0) {
      int index = find_process(target);
      if (index >= 0) {
        send_signal(index, number);
      }
    }
  }
  int readers = (int)((polled >> FORKABLE_WAKE_READER_SHIFT) & 0xff);
  int writers = (int)((polled >> FORKABLE_WAKE_WRITER_SHIFT) & 0xff);
  for (int pipe = 0; pipe < FORKABLE_PIPE_COUNT; pipe++) {
    if ((readers & (1 << pipe)) != 0) {
      wake_parked_reader(pipe);
    }
    if ((writers & (1 << pipe)) != 0) {
      wake_parked_writer(pipe);
    }
  }
}

static int count_runnable(void) {
  int count = 0;
  for (int index = 0; index < FORKABLE_MAX_PROCESSES; index++) {
    if (forkable_processes[index].state == FORKABLE_STATE_RUNNABLE) {
      count++;
    }
  }
  return count;
}

// A run that ends with every live process parked still asks the host once. An
// answer that moves something lets the run continue inside the same call, so a
// host does not have to resume again for a wake it already sent. The retry count
// keeps a host that answers without effect from spinning here.
static int drive_turns(void) {
  for (int attempt = 0; attempt < 8; attempt++) {
    int exit_code = run_turns();
    if (forkable_run_status != FORKABLE_RUN_BLOCKED) {
      return exit_code;
    }
    apply_poll_answer(poll_host_signal());
    if (count_runnable() == 0) {
      return exit_code;
    }
    forkable_run_status = FORKABLE_RUN_DONE;
    forkable_turn_budget = -1;
  }
  return forkable_processes[0].exit_code;
}

static int run_turns(void) {
  int window = -1;
  while ((window = queue_pop()) >= 0) {
    // A step run hands control back between turns, so the host can deliver a
    // signal into an instance that is in the middle of its own run.
    if (forkable_turn_budget == 0) {
      forkable_queue_head--;
      forkable_run_status = FORKABLE_RUN_STEP;
      break;
    }
    if (forkable_turn_budget > 0) {
      forkable_turn_budget--;
    }
    // A module that can ask JavaScript for work takes one answer per turn, and
    // that answer reaches two processes and every pipe at once.
    apply_poll_answer(poll_host_signal());
    forkable_process_t *process = &forkable_processes[window];
    if (process->state != FORKABLE_STATE_RUNNABLE) {
      continue;
    }
    forkable_current = window;
    load_image(window);

    // A pending signal is delivered before the frame is resumed, so a handler
    // runs in this image and a request the frame is parked on reports minus
    // one instead of finishing. A default action ends the process here.
    if (deliverable_signals(window) != 0) {
      int alive = deliver_pending_signals(window);
      save_image(window);
      if (!alive) {
        continue;
      }
      queue_push(window);
      continue;
    }

    // One turn resumes one frame, the top of the shadow stack. Nothing below
    // it runs, so the tree never lives on the wasm call stack. A fork can be
    // pending before the first turn when the ramp itself reached the fork
    // suspend, and then the frame must not be resumed before the copy. A frame
    // parked on a descriptor request is resumed only after the kernel has
    // completed that request, so the call reads a fresh result.
    void *frame = process->stack[process->depth - 1];
    // Two frames can be created during one resume, and then the child of the
    // frame on top is not on the stack yet. Resuming the caller before that
    // child has run would read the default result, so the child goes on top
    // first and the caller waits one more turn.
    void *pendingChild = forkable_frame_child(frame);
    if (pendingChild != 0 && !forkable_frame_done(pendingChild)) {
      if (process->depth >= FORKABLE_MAX_DEPTH) {
        forkable_debug_depth_overflow = 1;
        process->exit_code = -1;
        process->state = FORKABLE_STATE_EXITED;
        continue;
      }
      process->stack[process->depth++] = pendingChild;
      if (process->depth > process->max_depth) {
        process->max_depth = process->depth;
      }
      save_image(window);
      queue_push(window);
      continue;
    }
    if (!forkable_fork_pending && !forkable_frame_done(frame) &&
        process->io_mode == FORKABLE_IO_NONE) {
      forkable_frame_resume(frame);
    }
    save_image(window);

    // A signal the frame itself sent lands after the resume, so the frame does
    // not keep running past a raise or a kill to its own process.
    if (deliverable_signals(window) != 0) {
      int alive = deliver_pending_signals(window);
      save_image(window);
      if (!alive) {
        continue;
      }
    }

    // A signal to a process that exec'd out of this instance has to reach the
    // module that runs it, so the turn hands control back to the host.
    if (forkable_remote_signal_pending) {
      forkable_remote_signal_pending = 0;
      queue_push(window);
      forkable_run_status = FORKABLE_RUN_HOST_SIGNAL;
      break;
    }

    // A resume can create a child frame, either from a suspendable callee call
    // or from a callee that parks on a descriptor request during the same
    // resume. The child goes on top of the stack here, before the turn looks at
    // anything else, so the kernel drives it first and the caller only sees a
    // finished result when it continues.
    // A callee that reaches a fork during its own ramp is still a child frame,
    // so the push happens even with a fork pending. The push only changes the
    // shadow stack, and the fork copy later in the same turn carries the frame
    // into the new process.
    {
      void *spawned = forkable_frame_child(frame);
      if (spawned != 0) {
        if (process->depth >= FORKABLE_MAX_DEPTH) {
          forkable_debug_depth_overflow = 1;
          process->exit_code = -1;
          process->state = FORKABLE_STATE_EXITED;
          continue;
        }
        process->stack[process->depth++] = spawned;
        if (process->depth > process->max_depth) {
          process->max_depth = process->depth;
        }
        save_image(window);
        queue_push(window);
        continue;
      }
    }

    // A host exec hands the turn back to the host. The calling process waits
    // in the exec state until the host reports the exit code of the instance
    // that ran the new program.
    if (forkable_exec_path_pending) {
      forkable_exec_path_pending = 0;
      forkable_debug_execs++;
      // A request that did not fit the kernel buffers is refused before the
      // host is asked to start anything.
      if (forkable_exec_overflow) {
        process->exit_code = -1;
        process->state = FORKABLE_STATE_EXITED;
        wake_waiting_parent(process->parent_pid);
        continue;
      }
      // Each request takes a slot of its own. A pipeline that starts two
      // programs before the first one answers uses two slots, and the host can
      // drive both in any order because the slot names the request and the
      // process it belongs to.
      int slot = allocate_exec_slot();
      if (slot < 0) {
        process->exit_code = -1;
        process->state = FORKABLE_STATE_EXITED;
        wake_waiting_parent(process->parent_pid);
        continue;
      }
      forkable_exec_slots[slot].used = 1;
      fill_exec_slot(slot, window);
      export_exec_descriptors(window, slot);
      forkable_exec_current_slot = slot;
      int used_now = 0;
      for (int index = 0; index < FORKABLE_EXEC_SLOT_COUNT; index++) {
        if (forkable_exec_slots[index].used) {
          used_now++;
        }
      }
      if (used_now > forkable_exec_slot_peak) {
        forkable_exec_slot_peak = used_now;
      }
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
      close_cloexec_descriptors(window);
      memcpy(forkable_active, forkable_pristine, FORKABLE_IMAGE_SIZE);
      forkable_active_offset = forkable_pristine_offset;
      load_private(FORKABLE_PRISTINE_SLOT);
      load_libc_state(FORKABLE_PRISTINE_SLOT);
      void *new_root = forkable_exec_entry(0);
      process->depth = 1;
      process->max_depth = 1;
      process->stack[0] = new_root;
      // An exec resets every caught signal to its default action. The signal
      // mask is kept, the same way a real exec keeps it.
      process->signal_pending = 0;
      for (int number = 0; number < FORKABLE_SIGNAL_SLOTS; number++) {
        process->signal_handler[number] = (void *)FORKABLE_SIG_DFL;
        process->signal_handler_mask[number] = 0;
        process->signal_flags[number] = 0;
      }
      save_image(window);
      queue_push(window);
      continue;
    }

    // sigsuspend waits for a signal and nothing else, so the turn parks the
    // process until send_signal makes it runnable again.
    if (process->io_mode == FORKABLE_IO_SUSPEND) {
      process->state = FORKABLE_STATE_BLOCKED;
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

    // A name is resolved against the table of the instance that owns it. The
    // caller's own table comes first, because a name that program created is
    // private to it. A miss in a program that another instance started goes to
    // the host, which walks the chain of ancestors.
    if (process->io_mode == FORKABLE_IO_OPEN) {
      const char *path = (const char *)process->io_buffer;
      if (!forkable_host_names || find_file_slot(path) >= 0) {
        process->io_result = open_local(process, path, process->io_flags);
        process->io_mode = FORKABLE_IO_NONE;
        queue_push(window);
        continue;
      }
      copy_host_name(path);
      forkable_host_open_flags = process->io_flags;
      process->state = FORKABLE_STATE_IO;
      forkable_run_status = FORKABLE_RUN_HOST_OPEN;
      break;
    }

    if (process->io_mode == FORKABLE_IO_UNLINK) {
      const char *path = (const char *)process->io_buffer;
      // A name this program created is removed here. A name an ancestor
      // created is removed by that ancestor, through the host.
      int result = unlink_local(path);
      if (result == 0 || !forkable_host_names) {
        process->io_result = result;
        process->io_mode = FORKABLE_IO_NONE;
        queue_push(window);
        continue;
      }
      copy_host_name(path);
      process->state = FORKABLE_STATE_IO;
      forkable_run_status = FORKABLE_RUN_HOST_UNLINK;
      break;
    }

    if (process->io_mode == FORKABLE_IO_READ) {
      int fd = process->io_fd;
      int mode = (fd >= 0 && fd < FORKABLE_FD_MAX) ? process->fd_mode[fd] : 0;
      if (mode == FORKABLE_FD_RELAY_READ) {
        // The bytes sit in the pipe in the first instance, so the host copies
        // them into this image and reports how many it took.
        forkable_host_read_fd = fd;
        forkable_host_read_token = process->fd_pipe[fd];
        forkable_host_read_buffer =
            (unsigned char *)process->io_buffer + process->io_offset;
        forkable_host_read_size = process->io_count - process->io_offset;
        process->state = FORKABLE_STATE_IO;
        forkable_run_status = FORKABLE_RUN_HOST_READ;
        break;
      }
      if (mode == FORKABLE_FD_FILE_REMOTE) {
        // The bytes sit in the instance that opened the file. The host reads
        // them at the descriptor offset and hands the count back, and this
        // instance never sees the slot itself.
        forkable_host_read_fd = fd;
        forkable_host_read_token = process->fd_pipe[fd];
        forkable_host_read_buffer =
            (unsigned char *)process->io_buffer + process->io_offset;
        forkable_host_read_size = process->io_count - process->io_offset;
        forkable_host_file_offset = process->fd_offset[fd];
        process->state = FORKABLE_STATE_IO;
        forkable_run_status = FORKABLE_RUN_HOST_FILE_READ;
        break;
      }
      if (mode == FORKABLE_FD_FILE) {
        read_file_bytes(process, fd);
        save_image(window);
        queue_push(window);
        continue;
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
        forkable_host_write_buffer =
            (const unsigned char *)process->io_buffer + process->io_offset;
        // The host copies the bytes into the staging buffer before it forwards
        // them, so it never gets a size the staging buffer cannot hold.
        forkable_host_write_size = process->io_count - process->io_offset;
        if (forkable_host_write_size > FORKABLE_PIPE_SIZE) {
          forkable_host_write_size = FORKABLE_PIPE_SIZE;
        }
        process->state = FORKABLE_STATE_IO;
        forkable_run_status = FORKABLE_RUN_HOST_WRITE;
        break;
      }
      if (mode == FORKABLE_FD_FILE_REMOTE) {
        forkable_host_write_fd = fd;
        forkable_host_write_token = process->fd_pipe[fd];
        forkable_host_write_buffer =
            (const unsigned char *)process->io_buffer + process->io_offset;
        forkable_host_write_size = process->io_count - process->io_offset;
        if (forkable_host_write_size > FORKABLE_PIPE_SIZE) {
          forkable_host_write_size = FORKABLE_PIPE_SIZE;
        }
        forkable_host_file_offset = process->fd_offset[fd];
        process->state = FORKABLE_STATE_IO;
        forkable_run_status = FORKABLE_RUN_HOST_FILE_WRITE;
        break;
      }
      if (mode == FORKABLE_FD_FILE) {
        write_file_bytes(process, fd);
        save_image(window);
        queue_push(window);
        continue;
      }
      if (mode != FORKABLE_FD_WRITE) {
        process->io_result = -1;
        process->io_mode = FORKABLE_IO_NONE;
        queue_push(window);
        continue;
      }
      int pipe_index = process->fd_pipe[fd];
      forkable_pipe_t *pipe = &forkable_pipes[pipe_index];
      // A pipe with no reader is broken even when its buffer has room, so this
      // check comes before the space check.
      if (pipe->readers == 0) {
        void *handler = process->signal_handler[FORKABLE_SIGPIPE];
        if (handler != (void *)FORKABLE_SIG_DFL) {
          // An ignored signal and an installed handler both leave the write
          // with minus one. A handler is queued and runs at the next turn.
          process->io_result = -1;
          process->io_mode = FORKABLE_IO_NONE;
          report_errno(FORKABLE_EPIPE);
          if (handler != (void *)FORKABLE_SIG_IGN) {
            process->signal_pending |= 1u << FORKABLE_SIGPIPE;
          }
          queue_push(window);
          continue;
        }
        // The default action of SIGPIPE ends the process before the write
        // returns. The parent reads 141 as the status byte.
        end_process_with_signal(window, FORKABLE_SIGPIPE);
        continue;
      }
      int space = FORKABLE_PIPE_SIZE - pipe->count;
      int remaining = process->io_count - process->io_offset;
      if (space > 0) {
        int take = remaining < space ? remaining : space;
        const unsigned char *source =
            (const unsigned char *)process->io_buffer + process->io_offset;
        for (int byte = 0; byte < take; byte++) {
          pipe->data[(pipe->start + pipe->count) % FORKABLE_PIPE_SIZE] =
              source[byte];
          pipe->count++;
        }
        // A blocking write completes the whole buffer across turns, so the
        // offset is what a restart has to keep and what an interrupted call
        // reports as its partial count.
        process->io_offset += take;
        wake_pipe(pipe_index);
        note_host_readable(pipe_index);
        if (process->io_offset >= process->io_count ||
            (process->fd_flags[fd] & FORKABLE_O_NONBLOCK) != 0) {
          process->io_result = process->io_offset;
          process->io_mode = FORKABLE_IO_NONE;
          queue_push(window);
          continue;
        }
        process->state = FORKABLE_STATE_BLOCKED;
        continue;
      }
      if ((process->fd_flags[fd] & FORKABLE_O_NONBLOCK) != 0) {
        process->io_result = process->io_offset > 0 ? process->io_offset : -1;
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

    if (forkable_fork_pending) {
      forkable_fork_pending = 0;
      forkable_debug_pending++;
      // The child gets its own heap from the arena copy. A break past the
      // stride would stop the copy in the middle of the heap and leave both
      // processes writing the same bytes above it, so the call reports ENOMEM
      // and the caller keeps running with a failed fork.
      if (arena_size() > FORKABLE_ARENA_MAX) {
        process->fork_result = -1;
        forkable_debug_arena_refused++;
        report_errno(FORKABLE_ENOMEM);
        // The image was saved before the errno write, so the resume would load
        // the old value back over it.
        save_image(window);
        queue_push(window);
        continue;
      }
      int child_index = allocate_process_slot();
      if (child_index < 0) {
        // The process table is full. The call reports the failure instead of
        // leaving the earlier result in place, which would look like a child
        // that already exists. The caller is still queued, so its fork returns
        // and the rest of the script keeps running.
        process->fork_result = -1;
        report_errno(FORKABLE_EAGAIN);
        save_image(window);
        queue_push(window);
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
      // The handler table is inherited, a signal that was pending is not.
      child->signal_pending = 0;
      child->signal_blocked = process->signal_blocked;
      for (int number = 0; number < FORKABLE_SIGNAL_SLOTS; number++) {
        child->signal_handler[number] = process->signal_handler[number];
        child->signal_handler_mask[number] =
            process->signal_handler_mask[number];
        child->signal_flags[number] = process->signal_flags[number];
      }
      child->signal_saved_blocked = 0;
      for (int fd = 0; fd < FORKABLE_FD_MAX; fd++) {
        child->fd_mode[fd] = process->fd_mode[fd];
        child->fd_pipe[fd] = process->fd_pipe[fd];
        child->fd_flags[fd] = process->fd_flags[fd];
        child->fd_cloexec[fd] = process->fd_cloexec[fd];
        child->fd_offset[fd] = process->fd_offset[fd];
        child->fd_file_size[fd] = process->fd_file_size[fd];
        if (child->fd_mode[fd] == FORKABLE_FD_FILE_REMOTE) {
          // The remote slot belongs to another instance and the host holds one
          // reference for the whole session, so a fork adds nothing.
          continue;
        }
        if (child->fd_mode[fd] == FORKABLE_FD_FILE) {
          int file_index = child->fd_pipe[fd];
          if (file_index >= 0 && file_index < FORKABLE_FILE_COUNT) {
            forkable_files[file_index].open_count++;
          }
          continue;
        }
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
  // A run can end with every live process parked on something only the host can
  // supply. The status tells the host that, instead of letting it read the exit
  // code of a process that has not finished.
  if (forkable_run_status == FORKABLE_RUN_DONE &&
      forkable_processes[0].state != FORKABLE_STATE_EXITED) {
    for (int index = 0; index < FORKABLE_MAX_PROCESSES; index++) {
      if (forkable_processes[index].state == FORKABLE_STATE_BLOCKED) {
        forkable_run_status = FORKABLE_RUN_BLOCKED;
        break;
      }
    }
  }
  return forkable_processes[0].exit_code;
}

// The host calls this after it has run the new program and knows its exit code.
// The queue and the process table are already set up, so the loop continues
// from where the exec stopped it.
int forkable_kernel_resume(void) {
  forkable_run_status = FORKABLE_RUN_DONE;
  forkable_turn_budget = -1;
  return drive_turns();
}

// The host drives one turn at a time, so it can hand a signal to an instance
// that is running rather than parked on a host request. The queue, the process
// table and the images stay as they are between calls.
int forkable_kernel_step(void) {
  forkable_run_status = FORKABLE_RUN_DONE;
  forkable_turn_budget = 1;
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
