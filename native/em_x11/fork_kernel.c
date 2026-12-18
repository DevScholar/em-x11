// Two process kernel for the fork demo. The active image is the address space
// of the running process. Every saved image is a byte copy at the same base,
// so no pointer inside a frame needs relocation for the switch.
#include <signal.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

static int drive_turns(void);
static void relay_wait_push(int index);
static int find_process(int pid);
static void send_signal(int index, int number);
static void record_signal(int index, int number, int sender_pid, int code,
                          int status);
static void notify_child_exit(int child_index, int signal_number);
static void end_process_with_signal(int index, int number);

#define MICROKERNEL_IMAGE_SIZE 65536
#define MICROKERNEL_MAX_PROCESSES 8
#define MICROKERNEL_HEADER_SIZE 16
#define MICROKERNEL_QUEUE_SIZE 64
#define MICROKERNEL_MAX_DEPTH 16
#define MICROKERNEL_PRIVATE_MAX 2048
#define MICROKERNEL_STATIC_MAX 8192
#define MICROKERNEL_PRISTINE_SLOT MICROKERNEL_MAX_PROCESSES
// The exit handler table sits in the process entry instead of the libc one, so
// a fork copies it and a child that ends through `exit` cannot clear the
// registrations of its parent. The depth is the one musl uses.
#define MICROKERNEL_ATEXIT_MAX 32
// The arena is the range from __heap_base to the current break. Every process
// holds a copy of it, so the cap costs one stride per slot in the data segment
// and a fork past it is refused instead of handing the child bytes that the
// parent still writes.
#ifndef MICROKERNEL_ARENA_MAX
#define MICROKERNEL_ARENA_MAX (1024u * 1024u)
#endif
#define MICROKERNEL_MAX_GAPS 4
#define MICROKERNEL_PATH_MAX 128
#define MICROKERNEL_ARGUMENT_MAX 1024
#define MICROKERNEL_ARGUMENT_COUNT 8
#define MICROKERNEL_ENV_COUNT 8
#define MICROKERNEL_FD_MAX 16
#define MICROKERNEL_PIPE_COUNT 8
#define MICROKERNEL_PIPE_SIZE 128
#define MICROKERNEL_FD_READ 1
#define MICROKERNEL_FD_WRITE 2
#define MICROKERNEL_FD_RELAY 3
#define MICROKERNEL_FD_RELAY_READ 4
#define MICROKERNEL_FD_FILE 5
// A file descriptor that a nested program inherited. The slot lives in the
// instance that opened the file, so every access goes through the host.
#define MICROKERNEL_FD_FILE_REMOTE 6
#define MICROKERNEL_O_WRONLY 1
#define MICROKERNEL_O_RDWR 2
#define MICROKERNEL_O_CREAT 64
#define MICROKERNEL_O_TRUNC 512
#define MICROKERNEL_SEEK_SET 0
#define MICROKERNEL_SEEK_CUR 1
#define MICROKERNEL_SEEK_END 2
// The file table holds small named files inside the instance. A redirection in
// the shell demo needs a place to put a command output and read it back, and
// this table is that place.
#define MICROKERNEL_FILE_COUNT 4
#define MICROKERNEL_FILE_SIZE 128
#define MICROKERNEL_FILE_NAME 32
#define MICROKERNEL_IO_NONE 0
#define MICROKERNEL_IO_READ 1
#define MICROKERNEL_IO_WRITE 2
#define MICROKERNEL_IO_POLL 3
#define MICROKERNEL_IO_SELECT 4
#define MICROKERNEL_IO_SUSPEND 5
// open and unlink resolve a name, which can live in another instance, so both
// park the frame the same way a read does.
#define MICROKERNEL_IO_OPEN 6
#define MICROKERNEL_IO_UNLINK 7
// sigwait and sigwaitinfo park until one of the signals in the set is pending,
// so they take a request of their own and are resolved before a frame resumes.
// sigtimedwait shares the request and adds a limit, which is why the kind values
// are part of the same request instead of a separate one.
#define MICROKERNEL_IO_SIGWAIT 8
#define MICROKERNEL_SIGWAIT_PLAIN 0
#define MICROKERNEL_SIGWAIT_INFO 1
#define MICROKERNEL_SIGWAIT_TIMED 2
#define MICROKERNEL_POLLIN 1
#define MICROKERNEL_POLLOUT 4
#define MICROKERNEL_POLLHUP 16
#define MICROKERNEL_O_NONBLOCK 2048
#define MICROKERNEL_O_CLOEXEC 524288
#define MICROKERNEL_F_GETFD 1
#define MICROKERNEL_F_SETFD 2
#define MICROKERNEL_FD_CLOEXEC 1
#define MICROKERNEL_F_GETFL 3
#define MICROKERNEL_F_SETFL 4
#define MICROKERNEL_POLLFD_SIZE 8
// SIGKILL ends a process at once, whatever state it is in, and no table entry
// can catch, block or ignore it. The number sits before SIGUSR1 for that reason,
// because the kill path is checked before the handler table.
#define MICROKERNEL_SIGKILL 9
#define MICROKERNEL_SIGUSR1 10
#define MICROKERNEL_SIGUSR2 12
#define MICROKERNEL_SIGPIPE 13
#define MICROKERNEL_SIGTERM 15
// Emscripten follows musl, so SIGCHLD is 17. Its default action is ignore, and
// a parent only sees the signal when it installed a handler.
#define MICROKERNEL_SIGCHLD 17
// A stop takes the process out of the runnable set and a continue puts it back.
// SIGSTOP and SIGTSTP cannot be caught, blocked or ignored, so they never reach
// the handler table or the pending queue.
#define MICROKERNEL_SIGCONT 18
#define MICROKERNEL_SIGSTOP 19
#define MICROKERNEL_SIGTSTP 20
// The table covers every number a sigset_t can name up to the last bit of the
// mask. Real time numbers start at 32 here, which is the lower end of the range
// Linux reserves for them, and each one queues an instance of its own.
#define MICROKERNEL_SIGNAL_SLOTS 64
#define MICROKERNEL_SIGNAL_MASK 0xffffffffffffffffull
#define MICROKERNEL_SIG_RT_FIRST 32
// Pending signals live in a queue of instances, so a real time signal that
// arrives several times before the take keeps every instance in order.
#define MICROKERNEL_SIGNAL_QUEUE 16
#define MICROKERNEL_SIG_BLOCK 0
#define MICROKERNEL_SIG_UNBLOCK 1
#define MICROKERNEL_SIG_SETMASK 2
#define MICROKERNEL_SIG_DFL 0
// Emscripten uses -2 for SIG_IGN because 1 is a valid function address.
#define MICROKERNEL_SIG_IGN -2
// Emscripten reports WASI errno numbers, not the Linux ones. EINTR is 27 and
// EPIPE is 64 in wasi/api.h, so the kernel must not use 4 and 32.
#define MICROKERNEL_EINTR 27
// WASI numbers, like EINTR. EAGAIN is 6, EPIPE is 64 and ENOENT is 44.
#define MICROKERNEL_EAGAIN 6
#define MICROKERNEL_ECHILD 10
#define MICROKERNEL_EPERM 1
#define MICROKERNEL_ESRCH 3
#define MICROKERNEL_EPIPE 64
#define MICROKERNEL_ENOMEM 48
#define MICROKERNEL_ENOENT 44
#define MICROKERNEL_EINVAL 28
#define MICROKERNEL_SA_RESTART 0x10000000
// The flag that asks for a three argument handler. musl gives it the value 4,
// and the handler pointer shares its storage with the one argument form.
#define MICROKERNEL_SA_SIGINFO 0x00000004
#define MICROKERNEL_STATE_FREE 0
#define MICROKERNEL_STATE_RUNNABLE 1
#define MICROKERNEL_STATE_EXITED 2
#define MICROKERNEL_STATE_BLOCKED 3
#define MICROKERNEL_STATE_EXEC 4
#define MICROKERNEL_STATE_IO 5
// A stopped process keeps its frame and its descriptors and only leaves the run
// queue. A continue puts it back without touching anything else.
#define MICROKERNEL_STATE_STOPPED 6
#define MICROKERNEL_WNOHANG 1
// WUNTRACED and WSTOPPED are the same bit, one spelled for waitpid and one for
// waitid.
#define MICROKERNEL_WUNTRACED 2
#define MICROKERNEL_WSTOPPED 2
#define MICROKERNEL_WEXITED 4
#define MICROKERNEL_WCONTINUED 8
#define MICROKERNEL_WNOWAIT 0x01000000
// The two id types a waitid call can name here are P_PID and P_PGID. P_ALL and
// anything else matches every child, because no call waits on a session.
#define MICROKERNEL_P_PID 1
#define MICROKERNEL_P_PGID 2
#define MICROKERNEL_RUN_DONE 1
#define MICROKERNEL_RUN_EXEC 2
#define MICROKERNEL_RUN_HOST_WRITE 3
#define MICROKERNEL_RUN_HOST_READ 4
#define MICROKERNEL_RUN_HOST_SIGNAL 5
#define MICROKERNEL_RUN_STEP 6
#define MICROKERNEL_RUN_BLOCKED 7
#define MICROKERNEL_RUN_HOST_FILE_READ 8
#define MICROKERNEL_RUN_HOST_FILE_WRITE 9
// A name that a nested program wants resolved. The table belongs to the
// instance that opened the file, so the host looks the name up there and hands
// the caller a handle for the slot it found or created.
#define MICROKERNEL_RUN_HOST_OPEN 10
#define MICROKERNEL_RUN_HOST_UNLINK 11
// The wake kind is a bitmask, so one poll answer moves readers and writers of
// the same pipe together.
#define MICROKERNEL_WAKE_READER_SHIFT 32
#define MICROKERNEL_WAKE_WRITER_SHIFT 40
#define MICROKERNEL_NO_EXEC -1
// One slot per exec that is out at the same time. A shell that starts a
// pipeline without waiting between stages can have two programs running before
// either one answers, so one slot is not enough.
#define MICROKERNEL_EXEC_SLOT_COUNT 8

// Globals in this section stay shared by every process. Everything else that
// is mutable is listed in microkernel_state_private_regions and copied with the image.
#define MICROKERNEL_SHARED __attribute__((section("microkernel_shared")))

// The promise layout the pass emits. The result is two halves of a 64 bit cell,
// so a frame carries an i32, i64, float, double or pointer return without a per
// type struct. The kernel reads the whole cell for the root result, through
// forkable_frame_result_wide, and links frames through next. The last word is
// the end marker the exit suspend sets, which the kernel does not read.
typedef struct {
  int done;
  int result;
  int result_high;
  void *child;
  void *next;
  int ended;
} forkable_promise_t;

typedef struct {
  void *address;
  unsigned int size;
} microkernel_private_region_t;

typedef struct {
  unsigned char *start;
  unsigned char *end;
} microkernel_gap_t;

typedef struct {
  unsigned int frame_count;
  void *frame_head;
  unsigned int reserved[2];
} microkernel_image_header_t;

typedef struct {
  int used;
  int start;
  int count;
  int readers;
  int writers;
  unsigned char data[MICROKERNEL_PIPE_SIZE];
} microkernel_pipe_t;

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
  char name[MICROKERNEL_FILE_NAME];
  unsigned char data[MICROKERNEL_FILE_SIZE];
} microkernel_file_t;

// One exec slot holds everything the host needs to start a program for a
// process that stopped on a path exec. The strings are copied out of the
// process image before the host sees them, and the descriptor list is the set
// of pipe ends the program inherits.
typedef struct {
  int used;
  int process_index;
  int argument_count;
  int environment_count;
  char path[MICROKERNEL_PATH_MAX];
  char argument_block[MICROKERNEL_ARGUMENT_MAX];
  char *argument_storage[MICROKERNEL_ARGUMENT_COUNT];
  char *environment_storage[MICROKERNEL_ENV_COUNT];
  int fd_count;
  int fd_number[MICROKERNEL_FD_MAX];
  int fd_mode[MICROKERNEL_FD_MAX];
  int fd_token[MICROKERNEL_FD_MAX];
  int fd_offset[MICROKERNEL_FD_MAX];
  int fd_file_size[MICROKERNEL_FD_MAX];
} microkernel_exec_slot_t;

typedef struct {
  void *function;
  void *argument;
  int takes_argument;
} microkernel_atexit_entry_t;

// One delivery of one signal. A standard signal keeps at most one instance in
// the queue, the same way one bit does, and a real time signal keeps every
// instance it was sent with. The four fields are what a siginfo_t needs to be
// filled for a take, and what a handler that runs at a turn can report.
typedef struct {
  int number;
  int sender_pid;
  int code;
  int status;
} microkernel_signal_instance_t;

// The third argument of a three argument handler. Emscripten ships a ucontext
// header with no structure behind it, so the kernel owns this frame and the
// magic is what tells a real one from a pointer a caller made up. saved is the
// mask before the handler ran, handler is the mask it runs under, and a handler
// that writes handler and calls sigreturn gets that mask after it returns. The
// interrupted machine state has no register set here, because delivery happens
// at a turn boundary, so the frame carries the parked request instead.
#define MICROKERNEL_SIGFRAME_MAGIC 0x53494746u
typedef struct {
  unsigned int magic;
  unsigned int flags;
  unsigned int parked_kind;
  unsigned int number;
  unsigned int saved_low;
  unsigned int saved_high;
  unsigned int handler_low;
  unsigned int handler_high;
} microkernel_signal_frame_t;

typedef struct {
  int pid;
  int parent_pid;
  // A group and a session are inherited by a fork and kept by an exec, which is
  // the rule a shell relies on when it puts one child in a group of its own.
  int pgid;
  int session;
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
  // A waitid request fills a siginfo_t instead of a status word. The id type
  // tells it apart from a waitpid request, and the code, the event status and
  // the pid are what the completion writes into the caller structure.
  int wait_idtype;
  void *wait_info;
  int wait_code;
  int wait_event_status;
  // A stopped child leaves an event the parent has not taken yet, and a resume
  // leaves another. stop_signal is the number that took the child out of the
  // run queue, and the two flags say which events the parent still has to see.
  int stop_signal;
  int stop_pending;
  int continue_pending;
  // The signal that ended the process, zero for an exit. A waitid reports it as
  // CLD_KILLED instead of CLD_EXITED.
  int exit_signal;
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
  unsigned long long signal_pending;
  unsigned long long signal_blocked;
  unsigned long long signal_saved_blocked;
  unsigned long long signal_handler_mask[MICROKERNEL_SIGNAL_SLOTS];
  int signal_flags[MICROKERNEL_SIGNAL_SLOTS];
  void *signal_handler[MICROKERNEL_SIGNAL_SLOTS];
  // Every pending signal is an instance with its own sender, code and status.
  // The mask above is the same set folded into one word, which is what
  // sigpending reports and what decides whether a number is already queued.
  microkernel_signal_instance_t signal_queue[MICROKERNEL_SIGNAL_QUEUE];
  int signal_queue_count;
  // A parked sigwait keeps the set it watches in the process entry, so the turn
  // can re-evaluate it after a signal is recorded.
  unsigned long long signal_wait_set;
  void *signal_wait_number;
  void *signal_wait_info;
  const void *signal_wait_timeout;
  int signal_wait_kind;
  int signal_wait_result;
  // The frame a three argument handler receives, and the flag a sigreturn call
  // leaves behind so the turn knows to keep the mask the handler wrote.
  microkernel_signal_frame_t signal_frame;
  int sigreturn_pending;
  // A wait with a deadline shares one field with poll and select. The clock
  // reading is taken once when the request parks, and the turn that finds the
  // deadline behind it completes the call.
  long long wait_deadline;
  int wait_timed;
  void *io_read_set;
  void *io_write_set;
  void *io_except_set;
  void *io_timeout_pointer;
  int fd_mode[MICROKERNEL_FD_MAX];
  int fd_pipe[MICROKERNEL_FD_MAX];
  int fd_flags[MICROKERNEL_FD_MAX];
  int fd_cloexec[MICROKERNEL_FD_MAX];
  int fd_offset[MICROKERNEL_FD_MAX];
  // The size of the file behind a remote descriptor. A nested program only
  // knows the size the slot carried at exec time plus its own writes, because
  // the bytes themselves stay in the instance that opened the file.
  int fd_file_size[MICROKERNEL_FD_MAX];
  // The callbacks `exit` runs, in registration order. A wasm function type is
  // checked at the call, so an `atexit` callback and a `__cxa_atexit` callback
  // need different indirect calls and the entry carries which one it is. A
  // handler that already ran leaves a hole, because the count is what the run
  // consults and the entry is cleared before the call.
  int atexit_count;
  microkernel_atexit_entry_t atexit_entries[MICROKERNEL_ATEXIT_MAX];
  void *stack[MICROKERNEL_MAX_DEPTH];
} microkernel_process_t;

extern forkable_promise_t *forkable_frame_promise(void *frame);
extern void forkable_frame_resume(void *frame);
extern int forkable_frame_done(void *frame);
extern long long forkable_frame_result_wide(void *frame);
extern void *forkable_frame_child(void *frame);
extern microkernel_private_region_t *microkernel_state_private_regions;
extern unsigned int microkernel_private_region_count;
extern microkernel_private_region_t *microkernel_shared_regions;
extern unsigned int microkernel_shared_region_count;

// A module can provide this poll from JavaScript, so an instance that runs on
// its own can still take a wake or a signal the host queued for it. The answer is
// wide enough for two signals and a wake mask per direction, zero when nothing
// waits. A build without the hook returns zero and pays nothing for it.
#ifdef MICROKERNEL_HOST_POLL
extern long long microkernel_host_poll_signal(void);

static long long poll_host_signal(void) { return microkernel_host_poll_signal(); }
#else
static long long poll_host_signal(void) { return 0; }
#endif

// A wait that has a deadline needs a sleep, because a copied frame cannot yield
// the wasm thread on its own. A build that asks for the hook leaves the sleep to
// the embedder, which has a timer and a wake channel; the call blocks the thread
// for the requested time and returns when the timer fires or a wake cancels it.
// A build without the hook spins on the clock the way every earlier round did,
// so the other probes keep their behaviour and pay nothing for the hook.
// The three counters are for the probe, so a run can show how many times the
// deadline loop passed and what it asked the host to sleep.
int microkernel_debug_wait_passes MICROKERNEL_SHARED;
int microkernel_debug_sleep_calls MICROKERNEL_SHARED;
long long microkernel_debug_sleep_milliseconds MICROKERNEL_SHARED;

// The word the root frame packed when it returned. A program whose top frame
// returns ends through the same path an exit takes, so it raises the same
// SIGCHLD, and the status byte is the low byte of this word. The probe reads
// the whole word to show that a 64 bit or double return arrived intact.
long long microkernel_state_root_result_word MICROKERNEL_SHARED;

long long microkernel_root_result_word(void) {
  return microkernel_state_root_result_word;
}

#ifdef MICROKERNEL_HOST_SLEEP
extern void microkernel_host_sleep_milliseconds(int milliseconds);

static void sleep_host_milliseconds(int milliseconds) {
  microkernel_debug_sleep_calls++;
  microkernel_debug_sleep_milliseconds += milliseconds;
  microkernel_host_sleep_milliseconds(milliseconds);
}
#else
static void sleep_host_milliseconds(int milliseconds) { (void)milliseconds; }
#endif

// Both symbols come from the linker and only exist when libc is in the module.
// A weak undefined data symbol resolves to zero, so the kernel can ask for the
// libc path and fall back to the descriptor table when it is not there.
extern unsigned char __heap_base __attribute__((weak));
extern void *sbrk(int increment) __attribute__((weak));
// The stdio flush on exit is the same situation. A module linked through emcc
// has libc and a real function, and a bare bitcode probe has a null pointer.
extern int fflush(void *stream) __attribute__((weak));

static unsigned char microkernel_active[MICROKERNEL_IMAGE_SIZE] MICROKERNEL_SHARED;
static unsigned char microkernel_saved[MICROKERNEL_MAX_PROCESSES][MICROKERNEL_IMAGE_SIZE] MICROKERNEL_SHARED;
static unsigned char microkernel_private_saved[MICROKERNEL_MAX_PROCESSES + 1][MICROKERNEL_PRIVATE_MAX]
    MICROKERNEL_SHARED;
static unsigned int microkernel_private_saved_size[MICROKERNEL_MAX_PROCESSES + 1]
    MICROKERNEL_SHARED;
static unsigned char microkernel_static_saved[MICROKERNEL_MAX_PROCESSES + 1][MICROKERNEL_STATIC_MAX]
    MICROKERNEL_SHARED;
static unsigned int microkernel_static_saved_size[MICROKERNEL_MAX_PROCESSES + 1] MICROKERNEL_SHARED;
// The pristine slot sits one past the process slots, like the private and
// static tables, so the arena table carries the same extra entry.
static unsigned char microkernel_arena_saved[MICROKERNEL_MAX_PROCESSES + 1][MICROKERNEL_ARENA_MAX]
    MICROKERNEL_SHARED;
static unsigned int microkernel_arena_saved_size[MICROKERNEL_MAX_PROCESSES + 1]
    MICROKERNEL_SHARED;
static microkernel_gap_t microkernel_gaps[MICROKERNEL_MAX_GAPS] MICROKERNEL_SHARED;
static int microkernel_gap_count MICROKERNEL_SHARED;
static int microkernel_state_libc_mode MICROKERNEL_SHARED;
static unsigned int microkernel_state_static_bytes MICROKERNEL_SHARED;
static unsigned int microkernel_state_arena_bytes MICROKERNEL_SHARED;
static int microkernel_debug_libc_overflow MICROKERNEL_SHARED;
static int microkernel_debug_arena_refused MICROKERNEL_SHARED;
static unsigned int microkernel_saved_size[MICROKERNEL_MAX_PROCESSES] MICROKERNEL_SHARED;
static microkernel_process_t microkernel_processes[MICROKERNEL_MAX_PROCESSES] MICROKERNEL_SHARED;
static unsigned int microkernel_active_offset MICROKERNEL_SHARED = MICROKERNEL_HEADER_SIZE;
static int microkernel_current MICROKERNEL_SHARED;
static int microkernel_next_pid MICROKERNEL_SHARED = 2;
static int microkernel_fork_pending MICROKERNEL_SHARED;
static int microkernel_exit_pending MICROKERNEL_SHARED;
static int microkernel_exit_flush MICROKERNEL_SHARED;
static int microkernel_exit_code MICROKERNEL_SHARED;
static int microkernel_state_debug_waits MICROKERNEL_SHARED;
static unsigned char microkernel_pristine[MICROKERNEL_IMAGE_SIZE] MICROKERNEL_SHARED;
static unsigned int microkernel_pristine_offset MICROKERNEL_SHARED;
static int microkernel_pristine_valid MICROKERNEL_SHARED;
static int microkernel_exec_pending MICROKERNEL_SHARED;
static void *(*microkernel_exec_entry)(int) MICROKERNEL_SHARED;
static int microkernel_state_debug_execs MICROKERNEL_SHARED;
static int microkernel_exec_path_pending MICROKERNEL_SHARED;
static char microkernel_exec_path_buffer[MICROKERNEL_PATH_MAX] MICROKERNEL_SHARED;
static char microkernel_exec_argument_block[MICROKERNEL_ARGUMENT_MAX] MICROKERNEL_SHARED;
static char *microkernel_exec_argument_storage[MICROKERNEL_ARGUMENT_COUNT]
    MICROKERNEL_SHARED;
static char *microkernel_exec_environment_storage[MICROKERNEL_ENV_COUNT]
    MICROKERNEL_SHARED;
static int microkernel_exec_argument_count MICROKERNEL_SHARED;
static int microkernel_exec_environment_count MICROKERNEL_SHARED;
static int microkernel_exec_overflow MICROKERNEL_SHARED;
static int microkernel_state_run_status MICROKERNEL_SHARED = MICROKERNEL_RUN_DONE;
// A signal to a process that exec'd out of this instance goes to the host,
// which carries it to the module that runs the new program.
// A negative budget runs until the queue drains, a positive one stops after
// that many turns so the host can act between them.
static int microkernel_turn_budget MICROKERNEL_SHARED = -1;
static int microkernel_remote_signal_pending MICROKERNEL_SHARED;
static int microkernel_state_remote_signal_pid MICROKERNEL_SHARED;
static int microkernel_state_remote_signal_number MICROKERNEL_SHARED;

// A program that another instance started does not own the name table. Its open
// and unlink requests go to the host, which resolves the name in the instance
// that opened the file, so both sides see one namespace.
static int microkernel_host_names MICROKERNEL_SHARED;
static char microkernel_state_host_name[MICROKERNEL_FILE_NAME] MICROKERNEL_SHARED;
static int microkernel_host_open_flags MICROKERNEL_SHARED;

// A relayed request that found no bytes or no room waits here in arrival order.
// A pipe change wakes one waiter, so two programs that write into the same pipe
// take turns instead of retrying in the same order every round.
#define MICROKERNEL_RELAY_WAIT_COUNT 16
static int microkernel_relay_wait[MICROKERNEL_RELAY_WAIT_COUNT] MICROKERNEL_SHARED;
static int microkernel_relay_wait_head MICROKERNEL_SHARED;
static int microkernel_relay_wait_length MICROKERNEL_SHARED;
// The demo reads these two to show that a relayed write really parked and that
// a wake really moved it, instead of the pipe happening to have room.
static int microkernel_state_relay_stalls MICROKERNEL_SHARED;
static int microkernel_state_relay_wakes MICROKERNEL_SHARED;

// What the program in this instance sees as its start state. It belongs to the
// instance, not to a process, so it is shared and stays out of the per process
// region table.
const char *microkernel_start_path MICROKERNEL_SHARED;
int microkernel_start_argc MICROKERNEL_SHARED;
char **microkernel_start_argv MICROKERNEL_SHARED;
int microkernel_start_envc MICROKERNEL_SHARED;
char **microkernel_start_envp MICROKERNEL_SHARED;

// Pipes are instance wide. Each process holds fd numbers that point at one of
// these slots, so a fork copies the table and bumps the reference counts.
static microkernel_pipe_t microkernel_pipes[MICROKERNEL_PIPE_COUNT] MICROKERNEL_SHARED;
static microkernel_file_t microkernel_files[MICROKERNEL_FILE_COUNT] MICROKERNEL_SHARED;
static int microkernel_host_write_fd MICROKERNEL_SHARED;
static int microkernel_host_write_token MICROKERNEL_SHARED;
static const void *microkernel_host_write_buffer MICROKERNEL_SHARED;
static int microkernel_host_write_size MICROKERNEL_SHARED;
static char microkernel_state_host_buffer[MICROKERNEL_PIPE_SIZE] MICROKERNEL_SHARED;
static int microkernel_host_read_fd MICROKERNEL_SHARED;
static int microkernel_host_read_token MICROKERNEL_SHARED;
static const void *microkernel_host_read_buffer MICROKERNEL_SHARED;
static int microkernel_host_read_size MICROKERNEL_SHARED;
// The byte offset a remote file request works at. The slot lives in another
// instance, so the offset travels with the request instead of the descriptor.
static int microkernel_host_file_offset MICROKERNEL_SHARED;
static int microkernel_relay_valid[MICROKERNEL_FD_MAX] MICROKERNEL_SHARED;
static int microkernel_relay_token[MICROKERNEL_FD_MAX] MICROKERNEL_SHARED;
static int microkernel_relay_read_valid[MICROKERNEL_FD_MAX] MICROKERNEL_SHARED;
// A relayed read parks in the instance that reads, but the bytes arrive in the
// instance that owns the pipe, which may be two or more execs further up. That
// instance records the token here when a pipe becomes readable or its last
// writer closes, and the host forwards the wake to the instance that waits. The
// registry is one bit per pipe and the outbox holds the tokens recorded since
// the host last drained it, so the host never has to measure the pipe itself.
static unsigned int microkernel_host_reader_mask MICROKERNEL_SHARED;
static int microkernel_host_wake_outbox[MICROKERNEL_PIPE_COUNT] MICROKERNEL_SHARED;
static int microkernel_state_host_wake_count MICROKERNEL_SHARED;
static int microkernel_exec_current_slot MICROKERNEL_SHARED = MICROKERNEL_NO_EXEC;
static microkernel_exec_slot_t microkernel_exec_slots[MICROKERNEL_EXEC_SLOT_COUNT]
    MICROKERNEL_SHARED;
// The largest number of slots that were in use at the same time. The slot limit
// test reads it to show that the process table, not the slot table, is what
// stops the eighth exec.
static int microkernel_state_exec_slot_peak MICROKERNEL_SHARED;
static int microkernel_state_debug_requests MICROKERNEL_SHARED;
static int microkernel_state_debug_pending MICROKERNEL_SHARED;
static int microkernel_debug_private_overflow MICROKERNEL_SHARED;
static int microkernel_debug_depth_overflow MICROKERNEL_SHARED;
static unsigned int microkernel_private_total MICROKERNEL_SHARED;
static int microkernel_queue[MICROKERNEL_QUEUE_SIZE] MICROKERNEL_SHARED;
static int microkernel_queue_head MICROKERNEL_SHARED;
static int microkernel_queue_tail MICROKERNEL_SHARED;

void *microkernel_alloc(int size) {
  unsigned int aligned = ((unsigned int)size + 7u) & ~7u;
  void *block = microkernel_active + microkernel_active_offset;
  microkernel_active_offset += aligned;
  return block;
}

void microkernel_register_frame(void *frame) {
  microkernel_image_header_t *header = (microkernel_image_header_t *)microkernel_active;
  forkable_promise_t *promise = forkable_frame_promise(frame);
  promise->next = header->frame_head;
  header->frame_head = frame;
  header->frame_count++;
}

void microkernel_request_fork(void) {
  microkernel_fork_pending = 1;
  microkernel_state_debug_requests++;
}

int microkernel_debug_requests(void) { return microkernel_state_debug_requests; }

int microkernel_debug_pending(void) { return microkernel_state_debug_pending; }

int microkernel_debug_overflow(void) { return microkernel_debug_private_overflow; }

int microkernel_debug_waits(void) { return microkernel_state_debug_waits; }

int microkernel_debug_depth(void) { return microkernel_debug_depth_overflow; }

int microkernel_private_size(void) { return (int)microkernel_private_total; }

int microkernel_private_regions(void) { return (int)microkernel_private_region_count; }

int microkernel_libc_mode(void) { return microkernel_state_libc_mode; }

int microkernel_static_bytes(void) { return (int)microkernel_state_static_bytes; }

int microkernel_arena_bytes(void) { return (int)microkernel_state_arena_bytes; }

int microkernel_libc_overflow(void) { return microkernel_debug_libc_overflow; }

int microkernel_arena_limit(void) { return (int)MICROKERNEL_ARENA_MAX; }

int microkernel_arena_refused(void) { return microkernel_debug_arena_refused; }

int microkernel_fork_result(void) {
  return microkernel_processes[microkernel_current].fork_result;
}

int microkernel_getpid(void) { return microkernel_processes[microkernel_current].pid; }

static void save_private(int slot) {
  unsigned int offset = 0;
  for (unsigned int index = 0; index < microkernel_private_region_count; index++) {
    microkernel_private_region_t *region = &microkernel_state_private_regions[index];
    if (offset + region->size > MICROKERNEL_PRIVATE_MAX) {
      microkernel_debug_private_overflow = 1;
      break;
    }
    unsigned char *source = (unsigned char *)region->address;
    for (unsigned int byte = 0; byte < region->size; byte++) {
      microkernel_private_saved[slot][offset + byte] = source[byte];
    }
    offset += region->size;
  }
  microkernel_private_saved_size[slot] = offset;
}

static void load_private(int slot) {
  unsigned int offset = 0;
  for (unsigned int index = 0; index < microkernel_private_region_count; index++) {
    microkernel_private_region_t *region = &microkernel_state_private_regions[index];
    if (offset + region->size > MICROKERNEL_PRIVATE_MAX) {
      microkernel_debug_private_overflow = 1;
      break;
    }
    unsigned char *target = (unsigned char *)region->address;
    for (unsigned int byte = 0; byte < region->size; byte++) {
      target[byte] = microkernel_private_saved[slot][offset + byte];
    }
    offset += region->size;
  }
}

static void add_gap(unsigned char *start, unsigned char *end) {
  if (start >= end || microkernel_gap_count >= MICROKERNEL_MAX_GAPS) {
    return;
  }
  microkernel_gaps[microkernel_gap_count].start = start;
  microkernel_gaps[microkernel_gap_count].end = end;
  microkernel_gap_count++;
  microkernel_state_static_bytes += (unsigned int)(end - start);
}

// The static data of the program and of libc lies between the lowest mutable
// program global and the heap base. The kernel state is inside that span and
// has to stay shared, so the copy covers the span minus the shared section.
// Without libc the heap base is zero and the kernel keeps the descriptor path.
static void build_static_gaps(void) {
  microkernel_gap_count = 0;
  microkernel_state_static_bytes = 0;
  microkernel_state_libc_mode = 0;
  unsigned char *heapBase = (unsigned char *)&__heap_base;
  if (heapBase == 0 || sbrk == 0 || microkernel_private_region_count == 0) {
    return;
  }

  unsigned char *lowest = heapBase;
  for (unsigned int index = 0; index < microkernel_private_region_count; index++) {
    unsigned char *address = (unsigned char *)microkernel_state_private_regions[index].address;
    if (address < lowest) {
      lowest = address;
    }
  }

  unsigned char *sharedStart = 0;
  unsigned char *sharedEnd = 0;
  for (unsigned int index = 0; index < microkernel_shared_region_count; index++) {
    unsigned char *address = (unsigned char *)microkernel_shared_regions[index].address;
    unsigned char *limit = address + microkernel_shared_regions[index].size;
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

  if (microkernel_state_static_bytes > MICROKERNEL_STATIC_MAX) {
    microkernel_debug_libc_overflow = 1;
    microkernel_gap_count = 0;
    microkernel_state_static_bytes = 0;
    return;
  }
  microkernel_state_libc_mode = 1;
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
  if (!microkernel_state_libc_mode) {
    return;
  }
  unsigned int offset = 0;
  for (int index = 0; index < microkernel_gap_count; index++) {
    unsigned char *cursor = microkernel_gaps[index].start;
    while (cursor < microkernel_gaps[index].end) {
      microkernel_static_saved[slot][offset++] = *cursor++;
    }
  }
  microkernel_static_saved_size[slot] = offset;

  unsigned int size = arena_size();
  if (size > microkernel_state_arena_bytes) {
    microkernel_state_arena_bytes = size;
  }
  if (size > MICROKERNEL_ARENA_MAX) {
    // The copy stops at the cap. Only the bytes below it belong to this
    // process, and a fork with such a break is refused before it happens.
    microkernel_debug_libc_overflow = 1;
    size = MICROKERNEL_ARENA_MAX;
  }
  unsigned char *heapBase = (unsigned char *)&__heap_base;
  for (unsigned int byte = 0; byte < size; byte++) {
    microkernel_arena_saved[slot][byte] = heapBase[byte];
  }
  microkernel_arena_saved_size[slot] = size;
}

static void load_libc_state(int slot) {
  if (!microkernel_state_libc_mode) {
    return;
  }
  unsigned int offset = 0;
  for (int index = 0; index < microkernel_gap_count; index++) {
    unsigned char *cursor = microkernel_gaps[index].start;
    while (cursor < microkernel_gaps[index].end) {
      *cursor++ = microkernel_static_saved[slot][offset++];
    }
  }

  unsigned int size = microkernel_arena_saved_size[slot];
  unsigned char *heapBase = (unsigned char *)&__heap_base;
  for (unsigned int byte = 0; byte < size; byte++) {
    heapBase[byte] = microkernel_arena_saved[slot][byte];
  }
}

static void save_image(int index) {
  int slot = microkernel_processes[index].slot;
  unsigned int size = microkernel_active_offset;
  microkernel_saved_size[slot] = size;
  for (unsigned int byte = 0; byte < size; byte++) {
    microkernel_saved[slot][byte] = microkernel_active[byte];
  }
  save_private(slot);
  save_libc_state(slot);
}

static void load_image(int index) {
  int slot = microkernel_processes[index].slot;
  unsigned int size = microkernel_saved_size[slot];
  for (unsigned int byte = 0; byte < size; byte++) {
    microkernel_active[byte] = microkernel_saved[slot][byte];
  }
  microkernel_active_offset = size;
  load_private(slot);
  load_libc_state(slot);
}

static void queue_push(int index);

static int run_turns(void);

static void close_all_fds(int index);

// A stopped child and a resumed child are events a parent takes one at a time,
// the same way it takes an exit. The caller says which kinds it accepts, and a
// kind it does not accept stays in the table for a later call. A waitid asks
// with its own option bits, which is what the id type marks.
static int wait_takes_stop(microkernel_process_t *parent) {
  if (parent->wait_idtype >= 0) {
    return (parent->wait_options & MICROKERNEL_WSTOPPED) != 0;
  }
  return (parent->wait_options & MICROKERNEL_WUNTRACED) != 0;
}

static int wait_takes_continue(microkernel_process_t *parent) {
  return (parent->wait_options & MICROKERNEL_WCONTINUED) != 0;
}

// A wait target names one child, any child, or every child in a group. A pid of
// zero names the caller group, a negative pid names that group, and minus one
// names every child. A waitid P_PGID uses the same negative form.
static int child_matches_wait(microkernel_process_t *parent,
                              microkernel_process_t *child) {
  if (child->parent_pid != parent->pid) {
    return 0;
  }
  if (parent->wait_target > 0) {
    return child->pid == parent->wait_target;
  }
  if (parent->wait_target == 0) {
    return child->pgid == parent->pgid;
  }
  if (parent->wait_target == -1) {
    return 1;
  }
  return child->pgid == -parent->wait_target;
}

// The next event of one child, in the order the child produced it. A stop comes
// before the resume that followed it, and an exit clears both, because an ended
// child has no later state. The status word and the three siginfo fields are
// filled here, so both the waitpid and the waitid caller read one answer.
static int collect_child_event(microkernel_process_t *parent, int consume) {
  for (int index = 0; index < MICROKERNEL_MAX_PROCESSES; index++) {
    microkernel_process_t *child = &microkernel_processes[index];
    if (child->state == MICROKERNEL_STATE_FREE) {
      continue;
    }
    if (!child_matches_wait(parent, child)) {
      continue;
    }
    int pid = child->pid;
    if (child->stop_pending && wait_takes_stop(parent)) {
      parent->wait_status = ((child->stop_signal & 0xff) << 8) | 0x7f;
      parent->wait_code = CLD_STOPPED;
      parent->wait_event_status = child->stop_signal;
      if (consume) {
        child->stop_pending = 0;
      }
      return pid;
    }
    if (child->continue_pending && wait_takes_continue(parent)) {
      parent->wait_status = 0xffff;
      parent->wait_code = CLD_CONTINUED;
      parent->wait_event_status = MICROKERNEL_SIGCONT;
      if (consume) {
        child->continue_pending = 0;
      }
      return pid;
    }
    if (child->state != MICROKERNEL_STATE_EXITED) {
      continue;
    }
    // A waitid reports an exit only when WEXITED is set. A waitpid has no such
    // bit, so it always reports one.
    if (parent->wait_idtype >= 0 &&
        (parent->wait_options & MICROKERNEL_WEXITED) == 0) {
      continue;
    }
    // A died by signal status carries the number in the low byte, which is what
    // WIFSIGNALED and WTERMSIG read, and a plain exit carries the code above it.
    // exit_code keeps the shell form of 128 plus the number because the run
    // result reports it, so the two forms differ here and nowhere else.
    parent->wait_status = child->exit_signal != 0
                              ? (child->exit_signal & 0x7f)
                              : (child->exit_code & 0xff) << 8;
    parent->wait_code =
        child->exit_signal != 0 ? CLD_KILLED : CLD_EXITED;
    parent->wait_event_status =
        child->exit_signal != 0 ? child->exit_signal : child->exit_code;
    if (!consume) {
      return pid;
    }
    child->state = MICROKERNEL_STATE_FREE;
    child->pid = 0;
    child->parent_pid = 0;
    child->exit_code = 0;
    child->exit_signal = 0;
    child->stop_signal = 0;
    child->stop_pending = 0;
    child->continue_pending = 0;
    return pid;
  }
  return 0;
}

static int count_waitable_children(microkernel_process_t *parent) {
  int count = 0;
  for (int index = 0; index < MICROKERNEL_MAX_PROCESSES; index++) {
    microkernel_process_t *child = &microkernel_processes[index];
    if (child->state == MICROKERNEL_STATE_FREE) {
      continue;
    }
    if (child_matches_wait(parent, child)) {
      count++;
    }
  }
  return count;
}

static void wake_waiting_parent(int parent_pid) {
  for (int index = 0; index < MICROKERNEL_MAX_PROCESSES; index++) {
    microkernel_process_t *parent = &microkernel_processes[index];
    if (parent->pid != parent_pid || parent->state != MICROKERNEL_STATE_BLOCKED) {
      continue;
    }
    // A parent parked on a descriptor request has not asked about this child,
    // so the exit stays in the table as a zombie and the descriptor wake still
    // owns the process. Reaping here would clear a wait the parent never made
    // and hand the result of a later wait a child that is already gone.
    if (!parent->wait_active) {
      return;
    }
    int consume = (parent->wait_options & MICROKERNEL_WNOWAIT) == 0;
    int reaped = collect_child_event(parent, consume);
    if (reaped != 0) {
      parent->wait_result = reaped;
      parent->wait_active = 0;
      parent->state = MICROKERNEL_STATE_RUNNABLE;
      queue_push(index);
    }
    return;
  }
}

// A parent that installed a SIGCHLD handler hears about every child event. The
// bit is recorded whether or not the mask blocks the signal, so a parent that
// blocks SIGCHLD can read it back with sigpending and see the handler run when
// it lifts the mask. A parent with the default action and the signal unblocked
// hears nothing, because the delivery point drops the bit at once, which is the
// same observation Linux gives. A blocked signal stays pending even with the
// default action, so a parent without a handler can still take it with sigwait.
// The ignored form discards the signal. The collect happens before the signal is
// recorded, so the handler runs with the wait result in place and cannot turn a
// completed waitpid into EINTR.
static void notify_child_event(int child_index, int code, int status) {
  microkernel_process_t *child = &microkernel_processes[child_index];
  int parent_pid = child->parent_pid;
  if (parent_pid <= 0) {
    return;
  }
  int parent = find_process(parent_pid);
  if (parent < 0) {
    return;
  }
  microkernel_process_t *target = &microkernel_processes[parent];
  void *handler = target->signal_handler[MICROKERNEL_SIGCHLD];
  if (handler == (void *)MICROKERNEL_SIG_IGN) {
    return;
  }
  if (handler == (void *)MICROKERNEL_SIG_DFL &&
      (target->signal_blocked & (1ull << MICROKERNEL_SIGCHLD)) == 0) {
    return;
  }
  record_signal(parent, MICROKERNEL_SIGCHLD, child->pid, code, status);
}

static void notify_child_exit(int child_index, int signal_number) {
  microkernel_process_t *child = &microkernel_processes[child_index];
  notify_child_event(child_index, signal_number != 0 ? CLD_KILLED : CLD_EXITED,
                     signal_number != 0 ? signal_number : child->exit_code);
}

// exit ends one process. The frame parked on the exit suspend stays in the
// table untouched, because the scheduler never resumes a process in the exited
// state. The code keeps its low byte, the width the wait status carries.
static void end_process(int index, int code) {
  microkernel_process_t *process = &microkernel_processes[index];
  if (process->state == MICROKERNEL_STATE_EXITED) {
    return;
  }
  process->exit_code = code & 0xff;
  process->exit_signal = 0;
  // An ended child has no later state, so a stop the parent did not take yet is
  // dropped with the exit.
  process->stop_pending = 0;
  process->state = MICROKERNEL_STATE_EXITED;
  close_all_fds(index);
  wake_waiting_parent(process->parent_pid);
  notify_child_exit(index, 0);
}

// The pristine copy is the state before any frame exists, so an exec can hand
// the new program the data segment its own static initializers describe.
void microkernel_init(void) {
  // The ramp that follows runs in process zero, so a registration or a
  // descriptor it installs has to land in that entry even when an earlier run
  // of the same instance left the window elsewhere.
  microkernel_current = 0;
  build_static_gaps();
  memcpy(microkernel_pristine, microkernel_active, MICROKERNEL_IMAGE_SIZE);
  microkernel_pristine_offset = microkernel_active_offset;
  save_private(MICROKERNEL_PRISTINE_SLOT);
  save_libc_state(MICROKERNEL_PRISTINE_SLOT);
  microkernel_pristine_valid = 1;
}

void microkernel_request_exec(void *(*entry)(int)) {
  microkernel_exec_pending = 1;
  microkernel_exec_entry = entry;
}

int microkernel_debug_execs(void) { return microkernel_state_debug_execs; }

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

void microkernel_request_exec_path(const char *path,
                                       const char *const *argv,
                                       const char *const *envp) {
  unsigned int used = 0;
  unsigned int pathUsed = 0;
  microkernel_exec_argument_count = 0;
  microkernel_exec_environment_count = 0;
  microkernel_exec_overflow = 0;
  microkernel_exec_path_buffer[0] = 0;
  microkernel_exec_argument_block[0] = 0;
  if (path == 0 || copy_argument_string(microkernel_exec_path_buffer,
                                       MICROKERNEL_PATH_MAX, &pathUsed,
                                       path) != 0) {
    microkernel_exec_overflow = 1;
  }
  if (argv != 0) {
    for (int index = 0; index < MICROKERNEL_ARGUMENT_COUNT && argv[index] != 0;
         index++) {
      char *start = microkernel_exec_argument_block + used;
      if (copy_argument_string(microkernel_exec_argument_block,
                               MICROKERNEL_ARGUMENT_MAX, &used,
                               argv[index]) != 0) {
        microkernel_exec_overflow = 1;
        break;
      }
      microkernel_exec_argument_storage[microkernel_exec_argument_count++] = start;
    }
  }
  if (envp != 0) {
    for (int index = 0; index < MICROKERNEL_ENV_COUNT && envp[index] != 0;
         index++) {
      char *start = microkernel_exec_argument_block + used;
      if (copy_argument_string(microkernel_exec_argument_block,
                               MICROKERNEL_ARGUMENT_MAX, &used,
                               envp[index]) != 0) {
        microkernel_exec_overflow = 1;
        break;
      }
      microkernel_exec_environment_storage[microkernel_exec_environment_count++] =
          start;
    }
  }
  microkernel_start_path = microkernel_exec_path_buffer;
  microkernel_start_argc = microkernel_exec_argument_count;
  microkernel_start_argv = microkernel_exec_argument_storage;
  microkernel_start_envc = microkernel_exec_environment_count;
  microkernel_start_envp = microkernel_exec_environment_storage;
  microkernel_exec_path_pending = 1;
}

int microkernel_run_status(void) { return microkernel_state_run_status; }

int microkernel_exec_slot(void) { return microkernel_exec_current_slot; }

// The current slot is the last request the kernel handed over. A host that can
// run several programs at once has to look at every used slot, because the
// parent may take another request during a resume that was meant to move bytes.
int microkernel_exec_slot_used(int slot) {
  if (slot < 0 || slot >= MICROKERNEL_EXEC_SLOT_COUNT) {
    return 0;
  }
  return microkernel_exec_slots[slot].used;
}

int microkernel_exec_slot_count(void) {
  return MICROKERNEL_EXEC_SLOT_COUNT;
}

int microkernel_exec_slot_peak(void) { return microkernel_state_exec_slot_peak; }

const char *microkernel_exec_slot_path(int slot) {
  if (slot < 0 || slot >= MICROKERNEL_EXEC_SLOT_COUNT ||
      !microkernel_exec_slots[slot].used) {
    return 0;
  }
  return microkernel_exec_slots[slot].path;
}

int microkernel_exec_slot_argc(int slot) {
  if (slot < 0 || slot >= MICROKERNEL_EXEC_SLOT_COUNT ||
      !microkernel_exec_slots[slot].used) {
    return 0;
  }
  return microkernel_exec_slots[slot].argument_count;
}

const char *microkernel_exec_slot_argv(int slot, int index) {
  if (index < 0 || index >= microkernel_exec_slot_argc(slot)) {
    return 0;
  }
  return microkernel_exec_slots[slot].argument_storage[index];
}

int microkernel_exec_slot_envc(int slot) {
  if (slot < 0 || slot >= MICROKERNEL_EXEC_SLOT_COUNT ||
      !microkernel_exec_slots[slot].used) {
    return 0;
  }
  return microkernel_exec_slots[slot].environment_count;
}

const char *microkernel_exec_slot_env(int slot, int index) {
  if (index < 0 || index >= microkernel_exec_slot_envc(slot)) {
    return 0;
  }
  return microkernel_exec_slots[slot].environment_storage[index];
}

int microkernel_exec_slot_fd_count(int slot) {
  if (slot < 0 || slot >= MICROKERNEL_EXEC_SLOT_COUNT ||
      !microkernel_exec_slots[slot].used) {
    return 0;
  }
  return microkernel_exec_slots[slot].fd_count;
}

int microkernel_exec_slot_fd(int slot, int index) {
  if (index < 0 || index >= microkernel_exec_slot_fd_count(slot)) {
    return -1;
  }
  return microkernel_exec_slots[slot].fd_number[index];
}

int microkernel_exec_slot_fd_mode(int slot, int index) {
  if (index < 0 || index >= microkernel_exec_slot_fd_count(slot)) {
    return 0;
  }
  return microkernel_exec_slots[slot].fd_mode[index];
}

int microkernel_exec_slot_fd_token(int slot, int index) {
  if (index < 0 || index >= microkernel_exec_slot_fd_count(slot)) {
    return -1;
  }
  return microkernel_exec_slots[slot].fd_token[index];
}

int microkernel_exec_slot_fd_offset(int slot, int index) {
  if (index < 0 || index >= microkernel_exec_slot_fd_count(slot)) {
    return 0;
  }
  return microkernel_exec_slots[slot].fd_offset[index];
}

int microkernel_exec_slot_fd_file_size(int slot, int index) {
  if (index < 0 || index >= microkernel_exec_slot_fd_count(slot)) {
    return 0;
  }
  return microkernel_exec_slots[slot].fd_file_size[index];
}

// The single slot accessors read the slot the last exec request filled, so a
// host that only ever answers one exec keeps working unchanged.
const char *microkernel_exec_path(void) {
  return microkernel_exec_slot_path(microkernel_exec_current_slot);
}

int microkernel_exec_argc(void) {
  return microkernel_exec_slot_argc(microkernel_exec_current_slot);
}

const char *microkernel_exec_argv(int index) {
  return microkernel_exec_slot_argv(microkernel_exec_current_slot, index);
}

int microkernel_exec_envc(void) {
  return microkernel_exec_slot_envc(microkernel_exec_current_slot);
}

const char *microkernel_exec_env(int index) {
  return microkernel_exec_slot_env(microkernel_exec_current_slot, index);
}

int microkernel_exec_fd_count(void) {
  return microkernel_exec_slot_fd_count(microkernel_exec_current_slot);
}

int microkernel_exec_fd(int index) {
  return microkernel_exec_slot_fd(microkernel_exec_current_slot, index);
}

int microkernel_exec_fd_mode(int index) {
  return microkernel_exec_slot_fd_mode(microkernel_exec_current_slot, index);
}

int microkernel_exec_fd_token(int index) {
  return microkernel_exec_slot_fd_token(microkernel_exec_current_slot, index);
}

// The host fills this block in the new instance before the program starts. The
// layout is the path, then the argument strings, then one empty string, then
// the environment strings, then one empty string. Every string is NUL
// terminated, and the size the host reports bounds the walk.
char *microkernel_argument_block(void) {
  return microkernel_exec_argument_block;
}

int microkernel_argument_capacity(void) { return MICROKERNEL_ARGUMENT_MAX; }

int microkernel_parse_arguments(int size) {
  if (size <= 0 || size > MICROKERNEL_ARGUMENT_MAX) {
    return -1;
  }
  char *end = microkernel_exec_argument_block + size;
  char *cursor = microkernel_exec_argument_block;
  microkernel_start_path = cursor;
  while (cursor < end && *cursor != 0) {
    cursor++;
  }
  if (cursor >= end) {
    return -1;
  }
  cursor++;
  microkernel_start_argv = microkernel_exec_argument_storage;
  microkernel_start_argc = 0;
  while (cursor < end && *cursor != 0 &&
         microkernel_start_argc < MICROKERNEL_ARGUMENT_COUNT) {
    microkernel_start_argv[microkernel_start_argc++] = cursor;
    while (cursor < end && *cursor != 0) {
      cursor++;
    }
    cursor++;
  }
  if (cursor < end && *cursor == 0) {
    cursor++;
  }
  microkernel_start_envp = microkernel_exec_environment_storage;
  microkernel_start_envc = 0;
  while (cursor < end && *cursor != 0 &&
         microkernel_start_envc < MICROKERNEL_ENV_COUNT) {
    microkernel_start_envp[microkernel_start_envc++] = cursor;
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
void microkernel_complete_exec_slot(int slot, int code) {
  if (slot < 0 || slot >= MICROKERNEL_EXEC_SLOT_COUNT ||
      !microkernel_exec_slots[slot].used) {
    return;
  }
  int index = microkernel_exec_slots[slot].process_index;
  microkernel_exec_slots[slot].used = 0;
  if (microkernel_exec_current_slot == slot) {
    microkernel_exec_current_slot = MICROKERNEL_NO_EXEC;
  }
  if (index < 0 || index >= MICROKERNEL_MAX_PROCESSES) {
    return;
  }
  close_all_fds(index);
  microkernel_processes[index].exit_code = code;
  microkernel_processes[index].state = MICROKERNEL_STATE_EXITED;
  wake_waiting_parent(microkernel_processes[index].parent_pid);
}

void microkernel_complete_exec(int code) {
  microkernel_complete_exec_slot(microkernel_exec_current_slot, code);
}

// A relayed read parks in the instance that reads, and the bytes arrive in the
// instance that owns the pipe, which may be two or more execs up the chain. The
// owner records the token here, once, when the pipe becomes readable, and the
// host forwards that record to the instances that wait. The bit says a host
// reader is registered for the pipe, so an owner with no such reader pays one
// test per write and nothing else.
static void note_host_readable(int pipe_index) {
  if (pipe_index < 0 || pipe_index >= MICROKERNEL_PIPE_COUNT) {
    return;
  }
  if ((microkernel_host_reader_mask & (1u << pipe_index)) == 0) {
    return;
  }
  for (int index = 0; index < microkernel_state_host_wake_count; index++) {
    if (microkernel_host_wake_outbox[index] == pipe_index) {
      return;
    }
  }
  if (microkernel_state_host_wake_count < MICROKERNEL_PIPE_COUNT) {
    microkernel_host_wake_outbox[microkernel_state_host_wake_count++] = pipe_index;
  }
}

void microkernel_register_host_reader(int token) {
  if (token < 0 || token >= MICROKERNEL_PIPE_COUNT) {
    return;
  }
  microkernel_host_reader_mask |= 1u << token;
}

void microkernel_unregister_host_reader(int token) {
  if (token < 0 || token >= MICROKERNEL_PIPE_COUNT) {
    return;
  }
  microkernel_host_reader_mask &= ~(1u << token);
}

int microkernel_host_wake_count(void) { return microkernel_state_host_wake_count; }

int microkernel_host_wake_token(int index) {
  if (index < 0 || index >= microkernel_state_host_wake_count) {
    return -1;
  }
  return microkernel_host_wake_outbox[index];
}

void microkernel_host_wake_reset(void) { microkernel_state_host_wake_count = 0; }

// A process that blocks on a pipe is woken when the other side moves bytes or
// closes an end. The request stays in the process entry, so the next turn
// re-evaluates it from the current pipe state.
static void wake_pipe(int pipe_index) {
  for (int index = 0; index < MICROKERNEL_MAX_PROCESSES; index++) {
    microkernel_process_t *process = &microkernel_processes[index];
    if (process->state != MICROKERNEL_STATE_BLOCKED) {
      continue;
    }
    if (process->io_mode == MICROKERNEL_IO_NONE) {
      continue;
    }
    int fd = process->io_fd;
    if (fd < 0 || fd >= MICROKERNEL_FD_MAX) {
      continue;
    }
    if (process->fd_mode[fd] == 0 || process->fd_pipe[fd] != pipe_index) {
      continue;
    }
    process->state = MICROKERNEL_STATE_RUNNABLE;
    queue_push(index);
  }
  // A process inside poll or select waits on a set of descriptors, not on one
  // pipe, so any pipe change makes it re-evaluate the whole set.
  for (int index = 0; index < MICROKERNEL_MAX_PROCESSES; index++) {
    microkernel_process_t *process = &microkernel_processes[index];
    if (process->state != MICROKERNEL_STATE_BLOCKED) {
      continue;
    }
    if (process->io_mode != MICROKERNEL_IO_POLL &&
        process->io_mode != MICROKERNEL_IO_SELECT) {
      continue;
    }
    process->state = MICROKERNEL_STATE_RUNNABLE;
    queue_push(index);
  }
}

static void close_fd(int index, int fd) {
  microkernel_process_t *process = &microkernel_processes[index];
  if (fd < 0 || fd >= MICROKERNEL_FD_MAX) {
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
  if (mode == MICROKERNEL_FD_RELAY || mode == MICROKERNEL_FD_RELAY_READ ||
      mode == MICROKERNEL_FD_FILE_REMOTE) {
    return;
  }
  if (mode == MICROKERNEL_FD_FILE) {
    int file_index = pipe_index;
    if (file_index < 0 || file_index >= MICROKERNEL_FILE_COUNT) {
      return;
    }
    microkernel_file_t *file = &microkernel_files[file_index];
    if (file->open_count > 0) {
      file->open_count--;
    }
    if (!file->used && file->open_count == 0) {
      file->size = 0;
      file->name[0] = 0;
    }
    return;
  }
  if (pipe_index < 0 || pipe_index >= MICROKERNEL_PIPE_COUNT) {
    return;
  }
  microkernel_pipe_t *pipe = &microkernel_pipes[pipe_index];
  if (mode == MICROKERNEL_FD_READ) {
    pipe->readers--;
  }
  if (mode == MICROKERNEL_FD_WRITE) {
    pipe->writers--;
  }
  if (pipe->readers == 0 && pipe->writers == 0 && pipe->count == 0) {
    pipe->used = 0;
  }
  wake_pipe(pipe_index);
  // The last writer closing is the end of the stream, which is the other reason
  // an instance further down can stop waiting on a relayed read.
  if (mode == MICROKERNEL_FD_WRITE && pipe->writers == 0) {
    note_host_readable(pipe_index);
  }
}

static void close_all_fds(int index) {
  for (int fd = 0; fd < MICROKERNEL_FD_MAX; fd++) {
    close_fd(index, fd);
  }
}

int microkernel_pipe2(int *fds, int flags);

int microkernel_pipe(int *fds) {
  return microkernel_pipe2(fds, 0);
}

// pipe2 takes the same two descriptors and the open flags that matter here,
// which is a nonblocking pair. The caller pointer is written while this image
// is active.
int microkernel_pipe2(int *fds, int flags) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  int pipe_index = -1;
  for (int index = 0; index < MICROKERNEL_PIPE_COUNT; index++) {
    if (!microkernel_pipes[index].used) {
      pipe_index = index;
      break;
    }
  }
  if (pipe_index < 0 || fds == 0) {
    return -1;
  }
  int read_fd = -1;
  int write_fd = -1;
  for (int fd = 3; fd < MICROKERNEL_FD_MAX; fd++) {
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
  microkernel_pipe_t *pipe = &microkernel_pipes[pipe_index];
  pipe->used = 1;
  pipe->start = 0;
  pipe->count = 0;
  pipe->readers = 1;
  pipe->writers = 1;
  process->fd_mode[read_fd] = MICROKERNEL_FD_READ;
  process->fd_pipe[read_fd] = pipe_index;
  process->fd_mode[write_fd] = MICROKERNEL_FD_WRITE;
  process->fd_pipe[write_fd] = pipe_index;
  fds[0] = read_fd;
  fds[1] = write_fd;
  int open_flags = flags & MICROKERNEL_O_NONBLOCK;
  process->fd_flags[read_fd] = open_flags;
  process->fd_flags[write_fd] = open_flags;
  int close_on_exec = (flags & MICROKERNEL_O_CLOEXEC) != 0;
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

// The kernel measures a timeout with the libc monotonic clock, the same reading
// poll, select and sigtimedwait share. A bare bitcode probe links without libc,
// so the reference is weak and a module without the symbol never expires a
// deadline; every module that emcc links has it.
extern int clock_gettime(clockid_t clock, struct timespec *value)
    __attribute__((weak));

static long long wait_clock_milliseconds(void) {
  if (clock_gettime == 0) {
    return -1;
  }
  struct timespec value;
  if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) {
    return -1;
  }
  return (long long)value.tv_sec * 1000 + value.tv_nsec / 1000000;
}

// One conversion for the three calls that take a timeout. poll passes an int,
// select a timeval pointer and sigtimedwait a timespec pointer. A negative
// result is no limit, and a zero result is a single check with no wait.
static long long poll_timeout_milliseconds(int timeout) {
  return timeout < 0 ? -1 : (long long)timeout;
}

static long long timeval_timeout_milliseconds(const void *timeout) {
  if (timeout == 0) {
    return -1;
  }
  // Emscripten uses a 64 bit time_t, so the microseconds sit at the offset the
  // struct gives them and not at the second word of the object.
  const struct timeval *value = (const struct timeval *)timeout;
  if (value->tv_sec < 0 || value->tv_usec < 0) {
    return -1;
  }
  long long milliseconds =
      (long long)value->tv_sec * 1000 + value->tv_usec / 1000;
  if (milliseconds == 0 && (value->tv_sec != 0 || value->tv_usec != 0)) {
    return 1;
  }
  return milliseconds;
}

static long long timespec_timeout_milliseconds(const void *timeout) {
  if (timeout == 0) {
    return -1;
  }
  // tv_nsec follows a 64 bit tv_sec, so the layout of the caller struct is what
  // the conversion reads instead of a fixed second word.
  const struct timespec *value = (const struct timespec *)timeout;
  if (value->tv_sec < 0 || value->tv_nsec < 0) {
    return -1;
  }
  long long milliseconds =
      (long long)value->tv_sec * 1000 + value->tv_nsec / 1000000;
  if (milliseconds == 0 && (value->tv_sec != 0 || value->tv_nsec != 0)) {
    return 1;
  }
  return milliseconds;
}

// A wait that has a limit records the instant it gives up. A module without a
// clock leaves the field clear, so the call parks with no deadline instead of
// expiring at once.
static void wait_deadline_start(microkernel_process_t *process,
                                long long milliseconds) {
  process->wait_timed = 0;
  process->wait_deadline = 0;
  if (milliseconds <= 0) {
    return;
  }
  long long now = wait_clock_milliseconds();
  if (now < 0) {
    return;
  }
  process->wait_deadline = now + milliseconds;
  process->wait_timed = 1;
}

static int wait_deadline_reached(microkernel_process_t *process) {
  if (!process->wait_timed || process->wait_deadline == 0) {
    return 0;
  }
  long long now = wait_clock_milliseconds();
  if (now < 0) {
    return 0;
  }
  return now >= process->wait_deadline;
}

static int strings_equal(const char *left, const char *right) {
  while (*left != 0 && *left == *right) {
    left++;
    right++;
  }
  return *left == *right;
}

static int find_file_slot(const char *name) {
  for (int index = 0; index < MICROKERNEL_FILE_COUNT; index++) {
    if (microkernel_files[index].used &&
        strings_equal(microkernel_files[index].name, name)) {
      return index;
    }
  }
  return -1;
}

static int allocate_file_slot(const char *name) {
  for (int index = 0; index < MICROKERNEL_FILE_COUNT; index++) {
    // A slot whose name is gone but whose descriptors are still open keeps its
    // bytes, so it is not free for a new name yet.
    if (microkernel_files[index].used || microkernel_files[index].open_count > 0) {
      continue;
    }
    microkernel_files[index].used = 1;
    microkernel_files[index].size = 0;
    unsigned int length = 0;
    while (name[length] != 0 && length + 1 < MICROKERNEL_FILE_NAME) {
      microkernel_files[index].name[length] = name[length];
      length++;
    }
    microkernel_files[index].name[length] = 0;
    return index;
  }
  return -1;
}

// A descriptor table slot is searched from three, because the standard three
// stay free for a redirect.
static int allocate_descriptor(microkernel_process_t *process) {
  for (int fd = 3; fd < MICROKERNEL_FD_MAX; fd++) {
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
static int open_local(microkernel_process_t *process, const char *path, int flags) {
  if (path == 0 || path[0] == 0) {
    report_errno(MICROKERNEL_ENOENT);
    return -1;
  }
  int access = flags & 3;
  int slot = find_file_slot(path);
  if (access == 0) {
    if (slot < 0) {
      report_errno(MICROKERNEL_ENOENT);
      return -1;
    }
  } else {
    if (slot < 0) {
      slot = allocate_file_slot(path);
      if (slot < 0) {
        report_errno(MICROKERNEL_ENOENT);
        return -1;
      }
    }
    if ((flags & MICROKERNEL_O_TRUNC) != 0) {
      microkernel_files[slot].size = 0;
    }
  }
  int descriptor = allocate_descriptor(process);
  if (descriptor < 0) {
    return -1;
  }
  process->fd_mode[descriptor] = MICROKERNEL_FD_FILE;
  process->fd_pipe[descriptor] = slot;
  process->fd_flags[descriptor] = 0;
  process->fd_cloexec[descriptor] = 0;
  process->fd_offset[descriptor] = 0;
  process->fd_file_size[descriptor] = 0;
  microkernel_files[slot].open_count++;
  return descriptor;
}

// A file read never blocks, so it completes in the turn that asks for it. The
// offset moves with the copy, and a read at the end of the file reports zero.
static int read_file_bytes(microkernel_process_t *process, int fd) {
  microkernel_file_t *file = &microkernel_files[process->fd_pipe[fd]];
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
  process->io_mode = MICROKERNEL_IO_NONE;
  return take;
}

// A file write copies what fits, moves the offset and reports the count. The
// request buffer is small in this demo, so a partial write is the file bound
// and not a space wait.
static int write_file_bytes(microkernel_process_t *process, int fd) {
  microkernel_file_t *file = &microkernel_files[process->fd_pipe[fd]];
  int offset = process->fd_offset[fd];
  int room = MICROKERNEL_FILE_SIZE - offset;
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
  process->io_mode = MICROKERNEL_IO_NONE;
  return take;
}

// lseek moves the descriptor offset inside the file. A seek past the end is
// allowed and leaves the gap to be filled with zeros on the next write, while a
// negative offset or one past the slot is refused. The offset and the result are
// 64 bit because Emscripten declares the libc call that way.
long long microkernel_lseek(int fd, long long offset, int whence) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  if (fd < 0 || fd >= MICROKERNEL_FD_MAX) {
    return -1;
  }
  // A remote descriptor keeps its offset here and the size the slot carried at
  // exec time, so a seek from the end works without a host round trip. The size
  // only moves with this descriptor's own writes.
  if (process->fd_mode[fd] == MICROKERNEL_FD_FILE_REMOTE) {
    long long base = 0;
    if (whence == MICROKERNEL_SEEK_CUR) {
      base = process->fd_offset[fd];
    } else if (whence == MICROKERNEL_SEEK_END) {
      base = process->fd_file_size[fd];
    } else if (whence != MICROKERNEL_SEEK_SET) {
      report_errno(MICROKERNEL_EINVAL);
      return -1;
    }
    long long target = base + offset;
    if (target < 0 || target > MICROKERNEL_FILE_SIZE) {
      report_errno(MICROKERNEL_EINVAL);
      return -1;
    }
    process->fd_offset[fd] = (int)target;
    return target;
  }
  if (process->fd_mode[fd] != MICROKERNEL_FD_FILE) {
    return -1;
  }
  microkernel_file_t *file = &microkernel_files[process->fd_pipe[fd]];
  long long base = 0;
  if (whence == MICROKERNEL_SEEK_CUR) {
    base = process->fd_offset[fd];
  } else if (whence == MICROKERNEL_SEEK_END) {
    base = file->size;
  } else if (whence != MICROKERNEL_SEEK_SET) {
    report_errno(MICROKERNEL_EINVAL);
    return -1;
  }
  long long target = base + offset;
  if (target < 0 || target > MICROKERNEL_FILE_SIZE) {
    report_errno(MICROKERNEL_EINVAL);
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
    report_errno(MICROKERNEL_ENOENT);
    return -1;
  }
  int slot = find_file_slot(path);
  if (slot < 0) {
    report_errno(MICROKERNEL_ENOENT);
    return -1;
  }
  microkernel_files[slot].used = 0;
  microkernel_files[slot].name[0] = 0;
  if (microkernel_files[slot].open_count == 0) {
    microkernel_files[slot].size = 0;
  }
  return 0;
}

// The host copies a name into this buffer before it asks the instance that owns
// the table, so a path that lives in a parked image never has to be reachable.
static void copy_host_name(const char *path) {
  unsigned int length = 0;
  if (path != 0) {
    while (path[length] != 0 && length + 1 < MICROKERNEL_FILE_NAME) {
      microkernel_state_host_name[length] = path[length];
      length++;
    }
  }
  microkernel_state_host_name[length] = 0;
}

// The host switches this on for a program that another instance started. Its
// names are resolved by the host, which owns the table of the instance that
// opened the file.
void microkernel_enable_host_names(int enabled) {
  microkernel_host_names = enabled;
}

void microkernel_request_open(const char *path, int flags, int permission) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  process->io_mode = MICROKERNEL_IO_OPEN;
  process->io_buffer = (void *)path;
  process->io_flags = flags;
  process->io_permission = permission;
}

int microkernel_open_result(void) {
  return microkernel_processes[microkernel_current].io_result;
}

const char *microkernel_host_name(void) { return microkernel_state_host_name; }

int microkernel_open_flags(void) { return microkernel_host_open_flags; }

// The host answers an open with a handle for the slot, or minus one when the
// name is not there and the flags do not allow creating it. The descriptor
// lives here and points at the handle, so every later access is a host call.
void microkernel_open_complete(int token, int size) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  int descriptor = token >= 0 ? allocate_descriptor(process) : -1;
  if (descriptor < 0) {
    process->io_result = -1;
    report_errno(MICROKERNEL_ENOENT);
  } else {
    process->fd_mode[descriptor] = MICROKERNEL_FD_FILE_REMOTE;
    process->fd_pipe[descriptor] = token;
    process->fd_flags[descriptor] = 0;
    process->fd_cloexec[descriptor] = 0;
    process->fd_offset[descriptor] = 0;
    process->fd_file_size[descriptor] = size;
    process->io_result = descriptor;
  }
  process->io_mode = MICROKERNEL_IO_NONE;
  process->state = MICROKERNEL_STATE_RUNNABLE;
  save_image(microkernel_current);
  queue_push(microkernel_current);
}

// A name that no ancestor has and that the flags allow creating is created in
// the table of the calling program, so the name belongs to that program and to
// the programs it starts. The slot is in this instance, so the descriptor is
// local and the bytes never cross the host.
void microkernel_open_local_complete(int slot) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  int descriptor = slot >= 0 ? allocate_descriptor(process) : -1;
  if (descriptor < 0) {
    process->io_result = -1;
    report_errno(MICROKERNEL_ENOENT);
  } else {
    process->fd_mode[descriptor] = MICROKERNEL_FD_FILE;
    process->fd_pipe[descriptor] = slot;
    process->fd_flags[descriptor] = 0;
    process->fd_cloexec[descriptor] = 0;
    process->fd_offset[descriptor] = 0;
    process->fd_file_size[descriptor] = 0;
    microkernel_files[slot].open_count++;
    process->io_result = descriptor;
  }
  process->io_mode = MICROKERNEL_IO_NONE;
  process->state = MICROKERNEL_STATE_RUNNABLE;
  save_image(microkernel_current);
  queue_push(microkernel_current);
}

void microkernel_request_unlink(const char *path) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  process->io_mode = MICROKERNEL_IO_UNLINK;
  process->io_buffer = (void *)path;
}

int microkernel_unlink_result(void) {
  return microkernel_processes[microkernel_current].io_result;
}

void microkernel_unlink_complete(int result) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  process->io_result = result;
  if (result < 0) {
    report_errno(MICROKERNEL_ENOENT);
  }
  process->io_mode = MICROKERNEL_IO_NONE;
  process->state = MICROKERNEL_STATE_RUNNABLE;
  save_image(microkernel_current);
  queue_push(microkernel_current);
}

// The host calls these on the instance that owns the table, with the name
// already copied into the shared buffer. They return a slot or minus one and
// never touch the state of the process that is running there.
int microkernel_host_file_open(int flags, int permission) {
  (void)permission;
  int access = flags & 3;
  int slot = find_file_slot(microkernel_state_host_name);
  if (access == 0) {
    return slot;
  }
  if (slot < 0) {
    slot = allocate_file_slot(microkernel_state_host_name);
    if (slot < 0) {
      return -1;
    }
  }
  if ((flags & MICROKERNEL_O_TRUNC) != 0) {
    microkernel_files[slot].size = 0;
  }
  return slot;
}

int microkernel_host_file_unlink(void) {
  int slot = find_file_slot(microkernel_state_host_name);
  if (slot < 0) {
    return -1;
  }
  microkernel_files[slot].used = 0;
  microkernel_files[slot].name[0] = 0;
  if (microkernel_files[slot].open_count == 0) {
    microkernel_files[slot].size = 0;
  }
  return 0;
}

// The host walks the chain of ancestors with this, so a name stays visible to
// the programs below the one that created it and to nothing else.
int microkernel_host_file_find(void) {
  return find_file_slot(microkernel_state_host_name);
}

int microkernel_host_file_size(int slot) {
  if (slot < 0 || slot >= MICROKERNEL_FILE_COUNT) {
    return 0;
  }
  return microkernel_files[slot].size;
}

// The host calls these on the instance that opened the file. A nested program
// cannot read the slot, so every byte it asks for comes through here.
int microkernel_host_file_read(int slot, int offset, int size) {
  if (slot < 0 || slot >= MICROKERNEL_FILE_COUNT) {
    return 0;
  }
  microkernel_file_t *file = &microkernel_files[slot];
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
  if (take > MICROKERNEL_PIPE_SIZE) {
    take = MICROKERNEL_PIPE_SIZE;
  }
  for (int byte = 0; byte < take; byte++) {
    microkernel_state_host_buffer[byte] = (char)file->data[offset + byte];
  }
  return take;
}

int microkernel_host_file_write(int slot, int offset, int size) {
  if (slot < 0 || slot >= MICROKERNEL_FILE_COUNT) {
    return 0;
  }
  microkernel_file_t *file = &microkernel_files[slot];
  if (!file->used && file->open_count == 0) {
    return 0;
  }
  if (offset < 0 || offset > MICROKERNEL_FILE_SIZE) {
    return 0;
  }
  // The bytes arrive in the staging buffer, so only what fits there counts.
  if (size > MICROKERNEL_PIPE_SIZE) {
    size = MICROKERNEL_PIPE_SIZE;
  }
  int take = MICROKERNEL_FILE_SIZE - offset;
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
    file->data[offset + byte] = (unsigned char)microkernel_state_host_buffer[byte];
  }
  if (offset + take > file->size) {
    file->size = offset + take;
  }
  return take;
}

// The host holds one reference for every descriptor it handed to a nested
// program and drops it when that program finishes, so an unlinked slot lives
// until the nested session is over.
int microkernel_host_file_hold(int slot, int delta) {
  if (slot < 0 || slot >= MICROKERNEL_FILE_COUNT) {
    return -1;
  }
  microkernel_file_t *file = &microkernel_files[slot];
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

// A sigset_t is a bit array whose low two words hold signals one through
// sixty four. The kernel reads and writes those words through memcpy, so it
// does not depend on the struct layout or its alignment. A real time number
// lives in the second word, which is why both words are covered now.
static unsigned long long read_signal_set(const void *set) {
  unsigned int words[2] = {0, 0};
  memcpy(words, set, sizeof words);
  unsigned long long value = ((unsigned long long)words[1] << 32) | words[0];
  // A sigset_t bit is numbered from one, a kernel bit from zero.
  return (value << 1) & MICROKERNEL_SIGNAL_MASK;
}

static void write_signal_set(void *set, unsigned long long value) {
  unsigned long long shifted = (value >> 1) & (MICROKERNEL_SIGNAL_MASK >> 1);
  unsigned int words[2];
  words[0] = (unsigned int)(shifted & 0xffffffffull);
  words[1] = (unsigned int)(shifted >> 32);
  memset(set, 0, sizeof(sigset_t));
  memcpy(set, words, sizeof words);
}

static int is_real_time_signal(int number) {
  return number >= MICROKERNEL_SIG_RT_FIRST;
}

// The pending mask is derived from the queue, so the two can never disagree.
// A number stays set while any instance of it is queued.
static void pending_mask_refresh(microkernel_process_t *process) {
  unsigned long long mask = 0;
  for (int slot = 0; slot < process->signal_queue_count; slot++) {
    int number = process->signal_queue[slot].number;
    if (number > 0 && number < MICROKERNEL_SIGNAL_SLOTS) {
      mask |= 1ull << number;
    }
  }
  process->signal_pending = mask;
}

// A standard signal stays one instance while it is queued, which is the rule a
// single pending bit already carried. A real time signal appends every instance
// it was sent with, so three sends are three takes. A full queue drops the
// newest instance instead of overwriting one the caller has not taken.
static int enqueue_signal_instance(microkernel_process_t *process, int number,
                                   int sender_pid, int code, int status) {
  if (number <= 0 || number >= MICROKERNEL_SIGNAL_SLOTS) {
    return 0;
  }
  if (!is_real_time_signal(number)) {
    for (int slot = 0; slot < process->signal_queue_count; slot++) {
      if (process->signal_queue[slot].number == number) {
        return 1;
      }
    }
  }
  if (process->signal_queue_count >= MICROKERNEL_SIGNAL_QUEUE) {
    return 0;
  }
  microkernel_signal_instance_t *instance =
      &process->signal_queue[process->signal_queue_count++];
  instance->number = number;
  instance->sender_pid = sender_pid;
  instance->code = code;
  instance->status = status;
  pending_mask_refresh(process);
  return 1;
}

static void remove_signal_instance(microkernel_process_t *process, int position) {
  if (position < 0 || position >= process->signal_queue_count) {
    return;
  }
  for (int slot = position; slot + 1 < process->signal_queue_count; slot++) {
    process->signal_queue[slot] = process->signal_queue[slot + 1];
  }
  process->signal_queue_count--;
  pending_mask_refresh(process);
}

// Every instance of one number leaves together when the signal is dropped
// without a handler call.
static void remove_signal_number(microkernel_process_t *process, int number) {
  int slot = 0;
  while (slot < process->signal_queue_count) {
    if (process->signal_queue[slot].number == number) {
      remove_signal_instance(process, slot);
      continue;
    }
    slot++;
  }
}

// SIGKILL and SIGSTOP sit outside the handler table and the mask. A signal or
// sigaction call for one of them is refused with EINVAL, and a mask that names
// one keeps it out, which is the rule a caller can rely on with no handler
// installed and the reason a killed child cannot be caught.
static int is_uncatchable_signal(int number) {
  return number == MICROKERNEL_SIGKILL || number == MICROKERNEL_SIGSTOP;
}

// sigaction fills the same table as signal. The handler mask is kept next to
// the handler so a call blocks the signal itself plus the mask while it runs.
int microkernel_sigaction(int number, const void *action, void *previous) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  if (!is_modelled_signal(number)) {
    return -1;
  }
  if (is_uncatchable_signal(number)) {
    report_errno(MICROKERNEL_EINVAL);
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

// A handler that calls sigreturn asks the kernel to restore the mask its frame
// carries. A copied frame has no trampoline to unwind, so the call records the
// request and the handler still returns to the kernel, which then applies the
// mask the handler wrote into the frame. A pointer that does not carry the magic
// is refused, so a caller cannot make the kernel read an object it does not own.
int microkernel_sigreturn(const void *frame) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  const microkernel_signal_frame_t *context =
      (const microkernel_signal_frame_t *)frame;
  if (frame == 0 || context->magic != MICROKERNEL_SIGFRAME_MAGIC) {
    report_errno(MICROKERNEL_EINVAL);
    return -1;
  }
  process->sigreturn_pending = 1;
  return 0;
}

// sigsuspend swaps the mask and parks until a signal arrives. The request
// records the mask to restore, and the turn that delivers the handler puts the
// old mask back.
void microkernel_request_sigsuspend(const void *mask) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  process->signal_saved_blocked = process->signal_blocked;
  process->signal_blocked = mask != 0 ? read_signal_set(mask) : 0;
  process->io_mode = MICROKERNEL_IO_SUSPEND;
  process->io_result = -1;
}

int microkernel_sigsuspend_result(void) {
  return microkernel_processes[microkernel_current].io_result;
}

// Only the numbers the table can name matter. Reading the mask with the
// compiler layout keeps the caller's sigset_t untouched.
int microkernel_sigprocmask(int how, const void *set, void *previous) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  if (previous != 0) {
    write_signal_set(previous, process->signal_blocked);
  }
  if (set != 0) {
    unsigned long long incoming = read_signal_set(set);
    // A mask cannot hold back SIGKILL or SIGSTOP, so the two bits are dropped
    // from whatever the caller named instead of being stored.
    incoming &= ~((1ull << MICROKERNEL_SIGKILL) | (1ull << MICROKERNEL_SIGSTOP));
    if (how == MICROKERNEL_SIG_BLOCK) {
      process->signal_blocked |= incoming;
    } else if (how == MICROKERNEL_SIG_UNBLOCK) {
      process->signal_blocked &= ~incoming;
    } else if (how == MICROKERNEL_SIG_SETMASK) {
      process->signal_blocked = incoming;
    } else {
      return -1;
    }
  }
  return 0;
}

// sigpending reports the mask the process keeps for a later turn. The set holds
// every recorded bit, including the ones the mask blocks, because a caller uses
// the call to learn whether a blocked signal is still waiting. A delivery takes
// the bits out of the mask before the handler runs, so a handler that calls
// sigpending sees only what arrived during the handler.
int microkernel_sigpending(void *set) {
  if (set == 0) {
    return -1;
  }
  write_signal_set(set, microkernel_processes[microkernel_current].signal_pending);
  return 0;
}

// sigwait, sigwaitinfo and sigtimedwait park the frame until one of the signals
// in the set is pending. The request keeps the set, the two output pointers, the
// timeout pointer and which of the three calls asked, because the return value
// differs. sigwait reports zero and stores the number, sigwaitinfo reports the
// number and fills a siginfo_t, and sigtimedwait reports the number, fills the
// structure and gives up with EAGAIN when the deadline passes.
void microkernel_request_sigwait(const void *set, void *number, void *info,
                                     const void *timeout, int kind) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  process->signal_wait_set = set != 0 ? read_signal_set(set) : 0;
  process->signal_wait_number = number;
  process->signal_wait_info = info;
  process->signal_wait_timeout = timeout;
  process->signal_wait_kind = kind;
  process->signal_wait_result = -1;
  process->wait_timed = 0;
  process->wait_deadline = 0;
  process->io_mode = MICROKERNEL_IO_SIGWAIT;
}

int microkernel_sigwait_result(void) {
  return microkernel_processes[microkernel_current].signal_wait_result;
}

// A pending signal the set names is the one the call returns. The lowest
// pending number wins, and inside that number the instance that arrived first
// leaves the queue. Removing the instance is what makes the call consume the
// signal, so a later sigpending no longer reports it and no handler runs for it.
// The caller is the one that returns, not the default action.
static int take_waited_signal(microkernel_process_t *process,
                              microkernel_signal_instance_t *taken) {
  unsigned long long waiting = process->signal_pending & process->signal_wait_set;
  if (waiting == 0) {
    return 0;
  }
  int number = 0;
  while ((waiting & (1ull << number)) == 0) {
    number++;
  }
  for (int slot = 0; slot < process->signal_queue_count; slot++) {
    if (process->signal_queue[slot].number != number) {
      continue;
    }
    *taken = process->signal_queue[slot];
    remove_signal_instance(process, slot);
    return number;
  }
  return 0;
}

// A delivery takes the oldest instance of one number. A standard signal has at
// most one, and a real time number leaves the rest for the next turn.
static int take_signal_number(microkernel_process_t *process, int number,
                              microkernel_signal_instance_t *taken) {
  for (int slot = 0; slot < process->signal_queue_count; slot++) {
    if (process->signal_queue[slot].number != number) {
      continue;
    }
    *taken = process->signal_queue[slot];
    remove_signal_instance(process, slot);
    return 1;
  }
  return 0;
}

// The 128 byte siginfo_t keeps the fields at the offsets the musl layout gives
// them, and the four fields below are the ones an instance carries. Clearing
// the object first is what a real kernel does with the rest of the union.
static void fill_signal_info(const microkernel_signal_instance_t *taken,
                             void *info) {
  memset(info, 0, sizeof(siginfo_t));
  siginfo_t *detail = (siginfo_t *)info;
  detail->si_signo = taken->number;
  detail->si_errno = 0;
  detail->si_code = taken->code;
  if (taken->number == MICROKERNEL_SIGCHLD || taken->sender_pid != 0) {
    detail->si_pid = taken->sender_pid;
    detail->si_uid = 0;
    detail->si_status = taken->status;
  }
}

// The default action of the modelled signals ends the process with the shell
// convention of 128 plus the signal number. The descriptor table is released so
// the other end of a pipe sees the end of the stream.
static void end_process_with_signal(int index, int number) {
  microkernel_process_t *process = &microkernel_processes[index];
  process->io_mode = MICROKERNEL_IO_NONE;
  process->wait_active = 0;
  process->exit_code = 128 + number;
  process->exit_signal = number;
  // A process that dies from a signal has no later state either, so an untaken
  // stop or resume is dropped with it. A stopped child that is killed reports
  // the kill and never the stop it was sitting in.
  process->stop_signal = 0;
  process->stop_pending = 0;
  process->continue_pending = 0;
  close_all_fds(index);
  process->state = MICROKERNEL_STATE_EXITED;
  wake_waiting_parent(process->parent_pid);
  notify_child_exit(index, number);
}

// The five standard numbers keep their meaning, and the real time range is
// modelled with the same table, because a caller that wants a queue needs a
// number that carries one. The three job control numbers only change the run
// state of the target. Bit 64 of a sigset_t has no kernel bit in a 64 bit mask,
// so the last real time number stays out.
static int is_modelled_signal(int number) {
  if (number == MICROKERNEL_SIGKILL || number == MICROKERNEL_SIGUSR1 ||
      number == MICROKERNEL_SIGUSR2 || number == MICROKERNEL_SIGPIPE ||
      number == MICROKERNEL_SIGTERM || number == MICROKERNEL_SIGCHLD ||
      number == MICROKERNEL_SIGCONT || number == MICROKERNEL_SIGSTOP ||
      number == MICROKERNEL_SIGTSTP) {
    return 1;
  }
  return is_real_time_signal(number) && number < MICROKERNEL_SIGNAL_SLOTS;
}

// Every modelled signal shares one table. A null handler is the default action,
// the Emscripten SIG_IGN value is the ignored form and anything else is a
// function the kernel calls at a turn boundary.
void *microkernel_signal(int number, void *handler) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  if (!is_modelled_signal(number)) {
    return (void *)0;
  }
  if (is_uncatchable_signal(number)) {
    report_errno(MICROKERNEL_EINVAL);
    return (void *)-1;
  }
  void *previous = process->signal_handler[number];
  process->signal_handler[number] = handler;
  return previous;
}

// A stop takes the process out of the run queue and leaves its frame parked
// where it is. SIGSTOP and SIGTSTP cannot be caught, blocked or ignored, so the
// call never reaches the handler table or the pending queue. The parent gets a
// CLD_STOPPED event, which a waitpid with WUNTRACED or a waitid with WSTOPPED
// takes as a stopped status.
static int is_stop_signal(int number) {
  return number == MICROKERNEL_SIGSTOP || number == MICROKERNEL_SIGTSTP;
}

static void stop_process(int index, int number) {
  microkernel_process_t *process = &microkernel_processes[index];
  if (process->state == MICROKERNEL_STATE_FREE ||
      process->state == MICROKERNEL_STATE_EXITED ||
      process->state == MICROKERNEL_STATE_EXEC) {
    return;
  }
  process->state = MICROKERNEL_STATE_STOPPED;
  process->stop_signal = number;
  process->stop_pending = 1;
  notify_child_event(index, CLD_STOPPED, number);
  wake_waiting_parent(process->parent_pid);
}

// A continue puts a stopped process back in the run queue. A signal that did
// not stop anything only records the event, which is what a parent that asked
// for WCONTINUED sees. A stop the parent has not taken yet is dropped, because
// the child is no longer in the stopped state that event described.
static void continue_process(int index) {
  microkernel_process_t *process = &microkernel_processes[index];
  if (process->state == MICROKERNEL_STATE_FREE ||
      process->state == MICROKERNEL_STATE_EXITED ||
      process->state == MICROKERNEL_STATE_EXEC) {
    return;
  }
  int resumed = process->state == MICROKERNEL_STATE_STOPPED;
  if (resumed) {
    process->state = MICROKERNEL_STATE_RUNNABLE;
    queue_push(index);
  }
  process->stop_signal = 0;
  process->stop_pending = 0;
  process->continue_pending = 1;
  notify_child_event(index, CLD_CONTINUED, MICROKERNEL_SIGCONT);
  if (resumed) {
    wake_waiting_parent(process->parent_pid);
  }
}

// A signal is recorded as an instance and delivered at a turn of the target,
// because a handler only makes sense in the target image. An ignored signal
// changes nothing. A blocked process and a process parked on a host request are
// both made runnable so the delivery happens soon; the parked request keeps its
// state, so the delivery interrupts it. The three job control numbers take the
// stop and resume path instead, and a continue still queues an instance when a
// handler is installed for it.
static void record_signal(int index, int number, int sender_pid, int code,
                          int status) {
  microkernel_process_t *target = &microkernel_processes[index];
  if (number <= 0 || number >= MICROKERNEL_SIGNAL_SLOTS) {
    return;
  }
  if (target->state == MICROKERNEL_STATE_EXITED ||
      target->state == MICROKERNEL_STATE_FREE) {
    return;
  }
  // SIGKILL is the one signal no table and no mask can hold back. It ends the
  // process at the point of delivery, so a stopped target leaves the run queue
  // and its untaken stop event is replaced by the kill. The parent then reports
  // CLD_KILLED from both waitpid and waitid, the way Linux reports a killed
  // child and never the stop it was sitting in.
  if (number == MICROKERNEL_SIGKILL) {
    end_process_with_signal(index, MICROKERNEL_SIGKILL);
    return;
  }
  if (is_stop_signal(number)) {
    stop_process(index, number);
    return;
  }
  if (number == MICROKERNEL_SIGCONT) {
    continue_process(index);
    if (target->signal_handler[number] == (void *)MICROKERNEL_SIG_IGN) {
      return;
    }
    enqueue_signal_instance(target, number, sender_pid, code, status);
    return;
  }
  if (target->signal_handler[number] == (void *)MICROKERNEL_SIG_IGN) {
    return;
  }
  if (!enqueue_signal_instance(target, number, sender_pid, code, status)) {
    return;
  }
  if (target->state == MICROKERNEL_STATE_BLOCKED ||
      target->state == MICROKERNEL_STATE_IO) {
    target->state = MICROKERNEL_STATE_RUNNABLE;
    queue_push(index);
  }
}

// A signal this instance sends keeps the sender of the open process. SIGCHLD
// carries the child that ended instead, written by notify_child_exit.
static void send_signal(int index, int number) {
  record_signal(index, number, microkernel_processes[microkernel_current].pid,
                SI_USER, 0);
}

// A signal that reaches a process in another instance is carried by the host.
// The closed instance table has no slot for it, so the target only exists in
// the remote module, which delivers it against its own pid table.
int microkernel_deliver_signal(int pid, int number) {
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
// A group target names every process whose pgid matches, which is what a shell
// uses to end a job. A pid of zero names the caller group, minus one names every
// process but the caller and the init process, and any other negative pid names
// that group. Permission is not modelled, because every process in one instance
// is the same user.
int microkernel_kill(int pid, int number) {
  if (number == 0) {
    return find_process(pid) >= 0 ? 0 : -1;
  }
  if (!is_modelled_signal(number)) {
    return -1;
  }
  if (pid > 0) {
    int index = find_process(pid);
    if (index < 0) {
      report_errno(MICROKERNEL_ESRCH);
      return -1;
    }
    // An exec'd process lives in the other instance, which has its own table.
    if (microkernel_processes[index].state == MICROKERNEL_STATE_EXEC) {
      microkernel_remote_signal_pending = 1;
      microkernel_state_remote_signal_pid = pid;
      microkernel_state_remote_signal_number = number;
      return 0;
    }
    send_signal(index, number);
    return 0;
  }
  int caller = microkernel_current;
  int group = pid == 0 ? microkernel_processes[caller].pgid
                       : (pid == -1 ? -1 : -pid);
  int delivered = 0;
  for (int index = 0; index < MICROKERNEL_MAX_PROCESSES; index++) {
    microkernel_process_t *target = &microkernel_processes[index];
    if (target->state == MICROKERNEL_STATE_FREE ||
        target->state == MICROKERNEL_STATE_EXITED ||
        target->state == MICROKERNEL_STATE_EXEC) {
      continue;
    }
    if (group == -1) {
      // The caller and the init process are outside a broadcast, the way a real
      // kernel refuses to signal init.
      if (index == caller || target->pid == 1) {
        continue;
      }
    } else if (target->pgid != group) {
      continue;
    }
    send_signal(index, number);
    delivered = 1;
  }
  if (!delivered) {
    report_errno(MICROKERNEL_ESRCH);
    return -1;
  }
  return 0;
}

int microkernel_getpgrp(void) {
  return microkernel_processes[microkernel_current].pgid;
}

// A pid of zero names the caller, the same way a real call does.
int microkernel_getpgid(int pid) {
  int index = pid == 0 ? microkernel_current : find_process(pid);
  if (index < 0) {
    report_errno(MICROKERNEL_ESRCH);
    return -1;
  }
  return microkernel_processes[index].pgid;
}

int microkernel_getsid(int pid) {
  int index = pid == 0 ? microkernel_current : find_process(pid);
  if (index < 0) {
    report_errno(MICROKERNEL_ESRCH);
    return -1;
  }
  return microkernel_processes[index].session;
}

// A process may join a group in its own session, and a session leader may not
// change group at all. A group named by the target pid itself is always allowed,
// which is how a shell creates one before the child has run.
int microkernel_setpgid(int pid, int pgid) {
  microkernel_process_t *caller = &microkernel_processes[microkernel_current];
  int index = pid == 0 ? microkernel_current : find_process(pid);
  if (index < 0) {
    report_errno(MICROKERNEL_ESRCH);
    return -1;
  }
  microkernel_process_t *target = &microkernel_processes[index];
  if (target->state == MICROKERNEL_STATE_FREE ||
      target->state == MICROKERNEL_STATE_EXITED) {
    report_errno(MICROKERNEL_ESRCH);
    return -1;
  }
  if (index != microkernel_current && target->parent_pid != caller->pid) {
    report_errno(MICROKERNEL_ESRCH);
    return -1;
  }
  int group = pgid == 0 ? target->pid : pgid;
  if (group <= 0) {
    report_errno(MICROKERNEL_EINVAL);
    return -1;
  }
  if (target->session == target->pid) {
    report_errno(MICROKERNEL_EPERM);
    return -1;
  }
  int member = 0;
  for (int slot = 0; slot < MICROKERNEL_MAX_PROCESSES; slot++) {
    microkernel_process_t *other = &microkernel_processes[slot];
    if (other->state == MICROKERNEL_STATE_FREE) {
      continue;
    }
    if (other->pgid == group && other->session == target->session) {
      member = 1;
      break;
    }
  }
  if (!member && group != target->pid) {
    report_errno(MICROKERNEL_EPERM);
    return -1;
  }
  target->pgid = group;
  return 0;
}

// A session leader cannot start a session, so the call is for a child that
// inherited its parent group. The caller becomes the leader of a fresh session
// and of a group with its own pid.
int microkernel_setsid(void) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  if (process->pid == process->session) {
    report_errno(MICROKERNEL_EPERM);
    return -1;
  }
  process->session = process->pid;
  process->pgid = process->pid;
  return process->pid;
}

int microkernel_remote_signal_pid(void) { return microkernel_state_remote_signal_pid; }

int microkernel_remote_signal_number(void) {
  return microkernel_state_remote_signal_number;
}

int microkernel_raise(int number) {
  return microkernel_kill(microkernel_processes[microkernel_current].pid, number);
}

// The pending mask is delivered at a safe point, before a frame is resumed or
// right after it returns to the kernel. A handler runs in the target image. A
// request the process was parked on reports minus one, the same way an
// interrupted blocking call does.
// A masked signal stays pending, so the process keeps it until sigprocmask
// unblocks it. Only the deliverable bits are reported here.
static unsigned long long deliverable_signals(int index) {
  microkernel_process_t *process = &microkernel_processes[index];
  return process->signal_pending & ~process->signal_blocked;
}

// One turn delivers at most one instance of a number. A standard signal only
// ever has one queued, and a real time number that was sent several times
// leaves the rest behind for the next turn, because the handler runs once per
// delivery on a real kernel too.
static int deliver_pending_signals(int index) {
  microkernel_process_t *process = &microkernel_processes[index];
  unsigned long long deliverable = deliverable_signals(index);
  if (deliverable == 0) {
    return 1;
  }
  int restart = 1;
  int delivered = 0;
  for (int number = 0; number < MICROKERNEL_SIGNAL_SLOTS; number++) {
    if ((deliverable & (1ull << number)) == 0) {
      continue;
    }
    void *handler = process->signal_handler[number];
    if (handler == (void *)MICROKERNEL_SIG_IGN) {
      remove_signal_number(process, number);
      continue;
    }
    if (handler == (void *)MICROKERNEL_SIG_DFL) {
      // SIGCHLD is the one modelled signal whose default action is ignore, so
      // the instances are dropped instead of ending the parent. SIGCONT has
      // already resumed the target when it was recorded, so its instance only
      // exists for a handler and is dropped the same way.
      if (number == MICROKERNEL_SIGCHLD || number == MICROKERNEL_SIGCONT) {
        remove_signal_number(process, number);
        continue;
      }
      remove_signal_number(process, number);
      end_process_with_signal(index, number);
      return 0;
    }
    microkernel_signal_instance_t taken;
    if (!take_signal_number(process, number, &taken)) {
      continue;
    }
    // The running handler blocks its own signal and the mask from sigaction.
    unsigned long long saved = process->signal_blocked;
    unsigned long long running = saved | (1ull << number) |
                                 process->signal_handler_mask[number];
    process->signal_blocked = running;
    // A three argument handler gets the structure the take filled and the frame
    // the kernel keeps for it. A one argument handler gets the number alone.
    process->signal_frame.magic = MICROKERNEL_SIGFRAME_MAGIC;
    process->signal_frame.flags = (unsigned int)process->signal_flags[number];
    process->signal_frame.parked_kind = (unsigned int)process->io_mode;
    process->signal_frame.number = (unsigned int)number;
    process->signal_frame.saved_low = (unsigned int)(saved & 0xffffffffull);
    process->signal_frame.saved_high = (unsigned int)(saved >> 32);
    process->signal_frame.handler_low = (unsigned int)(running & 0xffffffffull);
    process->signal_frame.handler_high = (unsigned int)(running >> 32);
    process->sigreturn_pending = 0;
    if ((process->signal_flags[number] & MICROKERNEL_SA_SIGINFO) != 0) {
      siginfo_t detail;
      fill_signal_info(&taken, &detail);
      ((void (*)(int, void *, void *))handler)(number, &detail,
                                               &process->signal_frame);
    } else {
      ((void (*)(int))handler)(number);
    }
    // A handler that called sigreturn chooses the mask that follows it. One that
    // returned normally gets the mask from before the delivery back.
    if (process->sigreturn_pending) {
      process->signal_blocked =
          ((unsigned long long)process->signal_frame.handler_high << 32) |
          process->signal_frame.handler_low;
    } else {
      process->signal_blocked = saved;
    }
    process->sigreturn_pending = 0;
    delivered = 1;
    if ((process->signal_flags[number] & MICROKERNEL_SA_RESTART) == 0) {
      restart = 0;
    }
  }
  if (!delivered) {
    return 1;
  }
  // sigsuspend never restarts. It returns as soon as a handler runs, with the
  // mask the caller had before the call.
  if (process->io_mode == MICROKERNEL_IO_SUSPEND) {
    process->signal_blocked = process->signal_saved_blocked;
    process->io_result = -1;
    process->io_mode = MICROKERNEL_IO_NONE;
    report_errno(MICROKERNEL_EINTR);
    return 1;
  }
  // With SA_RESTART the request stays parked, so the next turn reissues it
  // against the current descriptor or child state.
  if (restart) {
    return 1;
  }
  // The interrupted request reports the same failure a real kernel gives.
  if (process->io_mode != MICROKERNEL_IO_NONE) {
    // A write that moved part of the buffer reports the count it moved, the way
    // an interrupted blocking write does.
    process->io_result = process->io_mode == MICROKERNEL_IO_WRITE &&
                                 process->io_offset > 0
                             ? process->io_offset
                             : -1;
    process->io_mode = MICROKERNEL_IO_NONE;
    report_errno(MICROKERNEL_EINTR);
  }
  if (process->wait_active) {
    process->wait_result = -1;
    process->wait_active = 0;
    report_errno(MICROKERNEL_EINTR);
  }
  return process->state == MICROKERNEL_STATE_EXITED ? 0 : 1;
}

int microkernel_dup2(int oldfd, int newfd) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  if (oldfd < 0 || oldfd >= MICROKERNEL_FD_MAX || newfd < 0 ||
      newfd >= MICROKERNEL_FD_MAX) {
    return -1;
  }
  if (process->fd_mode[oldfd] == 0) {
    return -1;
  }
  if (oldfd == newfd) {
    return newfd;
  }
  close_fd(microkernel_current, newfd);
  process->fd_mode[newfd] = process->fd_mode[oldfd];
  process->fd_pipe[newfd] = process->fd_pipe[oldfd];
  process->fd_flags[newfd] = process->fd_flags[oldfd];
  process->fd_offset[newfd] = process->fd_offset[oldfd];
  process->fd_file_size[newfd] = process->fd_file_size[oldfd];
  // A duplicated descriptor never carries the close on exec flag.
  process->fd_cloexec[newfd] = 0;
  // A file descriptor is a second holder of the same file slot, so an unlink
  // keeps the bytes until both of them close.
  if (process->fd_mode[newfd] == MICROKERNEL_FD_FILE) {
    int file_index = process->fd_pipe[newfd];
    if (file_index >= 0 && file_index < MICROKERNEL_FILE_COUNT) {
      microkernel_files[file_index].open_count++;
    }
  }
  int pipe_index = process->fd_pipe[newfd];
  if (pipe_index >= 0 && pipe_index < MICROKERNEL_PIPE_COUNT) {
    if (process->fd_mode[newfd] == MICROKERNEL_FD_READ) {
      microkernel_pipes[pipe_index].readers++;
    }
    if (process->fd_mode[newfd] == MICROKERNEL_FD_WRITE) {
      microkernel_pipes[pipe_index].writers++;
    }
  }
  return newfd;
}

int microkernel_close(int fd) {
  if (fd < 0 || fd >= MICROKERNEL_FD_MAX) {
    return -1;
  }
  if (microkernel_processes[microkernel_current].fd_mode[fd] == 0) {
    return -1;
  }
  close_fd(microkernel_current, fd);
  return 0;
}

void microkernel_request_read(int fd, void *buffer, int count) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  process->io_mode = MICROKERNEL_IO_READ;
  process->io_fd = fd;
  process->io_buffer = buffer;
  process->io_count = count;
  process->io_offset = 0;
}

int microkernel_read_result(void) {
  return microkernel_processes[microkernel_current].io_result;
}

void microkernel_request_write(int fd, const void *buffer, int count) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  process->io_mode = MICROKERNEL_IO_WRITE;
  process->io_fd = fd;
  process->io_buffer = (void *)buffer;
  process->io_count = count;
  process->io_offset = 0;
}

int microkernel_write_result(void) {
  return microkernel_processes[microkernel_current].io_result;
}

int microkernel_write_fd(void) { return microkernel_host_write_fd; }

int microkernel_write_token(void) { return microkernel_host_write_token; }

const void *microkernel_write_address(void) {
  return microkernel_host_write_buffer;
}

int microkernel_write_size(void) { return microkernel_host_write_size; }

void microkernel_write_complete(int count) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  int fd = process->io_fd;
  int blocking = (fd < 0 || fd >= MICROKERNEL_FD_MAX) ||
                 (process->fd_flags[fd] & MICROKERNEL_O_NONBLOCK) == 0;
  if (count > 0) {
    process->io_offset += count;
  }
  // A host that took part of the buffer leaves the request open, so the next
  // turn hands it the rest instead of the bytes it already has. A host that took
  // nothing parks a blocking request until the host reports room with
  // `microkernel_wake_writer`, so the call never reports a zero length
  // write. A nonblocking request ends with the count that landed.
  // Only a blocking request stays open. A nonblocking one reports what landed,
  // and a request that moved nothing reports the usual error.
  if (blocking && process->io_offset < process->io_count) {
    if (count > 0) {
      process->state = MICROKERNEL_STATE_RUNNABLE;
      queue_push(microkernel_current);
    } else {
      process->state = MICROKERNEL_STATE_BLOCKED;
      if (fd >= 0 && fd < MICROKERNEL_FD_MAX &&
          process->fd_mode[fd] == MICROKERNEL_FD_RELAY) {
        relay_wait_push(microkernel_current);
      }
    }
    return;
  }
  if (!blocking && count == 0 && process->io_offset == 0) {
    process->io_result = -1;
    report_errno(MICROKERNEL_EAGAIN);
    process->io_mode = MICROKERNEL_IO_NONE;
    process->state = MICROKERNEL_STATE_RUNNABLE;
    queue_push(microkernel_current);
    return;
  }
  process->io_result = process->io_offset;
  process->io_mode = MICROKERNEL_IO_NONE;
  process->state = MICROKERNEL_STATE_RUNNABLE;
  queue_push(microkernel_current);
}

char *microkernel_host_buffer(void) { return microkernel_state_host_buffer; }

// A relayed write that found no room waits in arrival order, so the wake below
// can hand the room to the process that asked first.
static void relay_wait_push(int index) {
  // A process that left the blocked state for another reason is dropped here,
  // so a dead entry never takes a place in the queue.
  int kept = 0;
  for (int offset = 0; offset < microkernel_relay_wait_length; offset++) {
    int position =
        (microkernel_relay_wait_head + offset) % MICROKERNEL_RELAY_WAIT_COUNT;
    int waiting = microkernel_relay_wait[position];
    if (microkernel_processes[waiting].state != MICROKERNEL_STATE_BLOCKED) {
      continue;
    }
    int target = (microkernel_relay_wait_head + kept) % MICROKERNEL_RELAY_WAIT_COUNT;
    microkernel_relay_wait[target] = waiting;
    kept++;
  }
  microkernel_relay_wait_length = kept;
  if (microkernel_relay_wait_length >= MICROKERNEL_RELAY_WAIT_COUNT) {
    return;
  }
  int position =
      (microkernel_relay_wait_head + microkernel_relay_wait_length) %
      MICROKERNEL_RELAY_WAIT_COUNT;
  microkernel_relay_wait[position] = index;
  microkernel_relay_wait_length++;
  microkernel_state_relay_stalls++;
}

// One waiter per call, the oldest one that matches the token. The host calls
// again after it moves more bytes, so a pipe that frees in parts feeds the
// waiters in the order they arrived.
static int relay_wait_wake(int token, int io_mode, int fd_mode) {
  for (int offset = 0; offset < microkernel_relay_wait_length; offset++) {
    int position =
        (microkernel_relay_wait_head + offset) % MICROKERNEL_RELAY_WAIT_COUNT;
    int index = microkernel_relay_wait[position];
    microkernel_process_t *process = &microkernel_processes[index];
    if (process->state != MICROKERNEL_STATE_BLOCKED ||
        process->io_mode != io_mode) {
      continue;
    }
    int fd = process->io_fd;
    if (fd < 0 || fd >= MICROKERNEL_FD_MAX || process->fd_mode[fd] != fd_mode ||
        process->fd_pipe[fd] != token) {
      continue;
    }
    for (int shift = offset; shift + 1 < microkernel_relay_wait_length; shift++) {
      int from =
          (microkernel_relay_wait_head + shift + 1) % MICROKERNEL_RELAY_WAIT_COUNT;
      int to = (microkernel_relay_wait_head + shift) % MICROKERNEL_RELAY_WAIT_COUNT;
      microkernel_relay_wait[to] = microkernel_relay_wait[from];
    }
    microkernel_relay_wait_length--;
    process->state = MICROKERNEL_STATE_RUNNABLE;
    queue_push(index);
    microkernel_state_relay_wakes++;
    return 1;
  }
  return 0;
}

// The host calls this after it freed room in a pipe, so a process parked on a
// relayed write can ask again.
static int wake_parked_writer(int token) {
  return relay_wait_wake(token, MICROKERNEL_IO_WRITE, MICROKERNEL_FD_RELAY);
}

int microkernel_wake_writer(int token) {
  return wake_parked_writer(token);
}

int microkernel_host_capacity(void) { return MICROKERNEL_PIPE_SIZE; }

// How much room a pipe has right now. The host asks before it wakes a parked
// relayed writer, so a wake always has something to hand over.
int microkernel_pipe_space(int token) {
  if (token < 0 || token >= MICROKERNEL_PIPE_COUNT || !microkernel_pipes[token].used) {
    return -1;
  }
  return MICROKERNEL_PIPE_SIZE - microkernel_pipes[token].count;
}

// How many bytes a pipe holds and how many writers it has left. The host uses
// both before it wakes a parked relayed reader, because an empty pipe with no
// writer is the end of the stream and has to wake the reader too.
int microkernel_pipe_bytes(int token) {
  if (token < 0 || token >= MICROKERNEL_PIPE_COUNT || !microkernel_pipes[token].used) {
    return -1;
  }
  return microkernel_pipes[token].count;
}

int microkernel_pipe_writers(int token) {
  if (token < 0 || token >= MICROKERNEL_PIPE_COUNT || !microkernel_pipes[token].used) {
    return -1;
  }
  return microkernel_pipes[token].writers;
}

// The second instance forwards a write to the pipe that lives here. The host
// copies the bytes into the staging buffer first, so this only appends what
// fits and wakes the blocked reader.
int microkernel_host_write(int token, int size) {
  if (token < 0 || token >= MICROKERNEL_PIPE_COUNT) {
    return -1;
  }
  microkernel_pipe_t *pipe = &microkernel_pipes[token];
  if (!pipe->used) {
    return -1;
  }
  int space = MICROKERNEL_PIPE_SIZE - pipe->count;
  if (size > space) {
    size = space;
  }
  for (int byte = 0; byte < size; byte++) {
    pipe->data[(pipe->start + pipe->count) % MICROKERNEL_PIPE_SIZE] =
        (unsigned char)microkernel_state_host_buffer[byte];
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
  microkernel_process_t *process = &microkernel_processes[index];
  if (fd < 0 || fd >= MICROKERNEL_FD_MAX) {
    return 0;
  }
  int mode = process->fd_mode[fd];
  if (mode == MICROKERNEL_FD_RELAY_READ) {
    return 1;
  }
  // A file is always ready, because the bytes sit in the instance arena. A
  // remote file is ready too, and the host answers the request.
  if (mode == MICROKERNEL_FD_FILE || mode == MICROKERNEL_FD_FILE_REMOTE) {
    return 1;
  }
  if (mode != MICROKERNEL_FD_READ) {
    return 0;
  }
  microkernel_pipe_t *pipe = &microkernel_pipes[process->fd_pipe[fd]];
  return pipe->count > 0 || pipe->writers == 0;
}

static int fd_write_ready(int index, int fd) {
  microkernel_process_t *process = &microkernel_processes[index];
  if (fd < 0 || fd >= MICROKERNEL_FD_MAX) {
    return 0;
  }
  int mode = process->fd_mode[fd];
  if (mode == MICROKERNEL_FD_RELAY) {
    return 1;
  }
  if (mode == MICROKERNEL_FD_FILE || mode == MICROKERNEL_FD_FILE_REMOTE) {
    return 1;
  }
  if (mode != MICROKERNEL_FD_WRITE) {
    return 0;
  }
  microkernel_pipe_t *pipe = &microkernel_pipes[process->fd_pipe[fd]];
  return pipe->count < MICROKERNEL_PIPE_SIZE || pipe->readers == 0;
}

int microkernel_fcntl(int fd, int command, int argument) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  if (fd < 0 || fd >= MICROKERNEL_FD_MAX || process->fd_mode[fd] == 0) {
    return -1;
  }
  if (command == MICROKERNEL_F_GETFL) {
    return process->fd_flags[fd];
  }
  if (command == MICROKERNEL_F_SETFL) {
    process->fd_flags[fd] = argument & MICROKERNEL_O_NONBLOCK;
    return 0;
  }
  if (command == MICROKERNEL_F_GETFD) {
    return process->fd_cloexec[fd] ? MICROKERNEL_FD_CLOEXEC : 0;
  }
  if (command == MICROKERNEL_F_SETFD) {
    process->fd_cloexec[fd] = (argument & MICROKERNEL_FD_CLOEXEC) != 0;
    return 0;
  }
  return -1;
}

void microkernel_request_poll(void *descriptors, int count, int timeout) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  process->io_mode = MICROKERNEL_IO_POLL;
  process->io_buffer = descriptors;
  process->io_count = count;
  process->io_timeout = timeout;
  process->io_result = 0;
}

int microkernel_poll_result(void) {
  return microkernel_processes[microkernel_current].io_result;
}

void microkernel_request_select(int count, void *read_set, void *write_set,
                                    void *except_set, void *timeout) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  process->io_mode = MICROKERNEL_IO_SELECT;
  process->io_count = count;
  process->io_read_set = read_set;
  process->io_write_set = write_set;
  process->io_except_set = except_set;
  process->io_timeout_pointer = timeout;
  process->io_result = 0;
}

int microkernel_select_result(void) {
  return microkernel_processes[microkernel_current].io_result;
}

// The second instance cannot reach the pipe, so the host carries the bytes. It
// reads this end, then returns the count through read_complete.
int microkernel_read_fd(void) { return microkernel_host_read_fd; }

int microkernel_read_token(void) { return microkernel_host_read_token; }

const void *microkernel_read_address(void) { return microkernel_host_read_buffer; }

int microkernel_read_size(void) { return microkernel_host_read_size; }

int microkernel_host_read(int token, int size) {
  if (token < 0 || token >= MICROKERNEL_PIPE_COUNT) {
    return -1;
  }
  microkernel_pipe_t *pipe = &microkernel_pipes[token];
  if (!pipe->used) {
    return -1;
  }
  if (pipe->count == 0) {
    return pipe->writers == 0 ? 0 : -1;
  }
  int take = size < pipe->count ? size : pipe->count;
  for (int byte = 0; byte < take; byte++) {
    microkernel_state_host_buffer[byte] =
        (char)pipe->data[(pipe->start + byte) % MICROKERNEL_PIPE_SIZE];
  }
  pipe->start = (pipe->start + take) % MICROKERNEL_PIPE_SIZE;
  pipe->count -= take;
  wake_pipe(token);
  return take;
}

void microkernel_read_complete(int count) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  int fd = process->io_fd;
  int blocking = (fd < 0 || fd >= MICROKERNEL_FD_MAX) ||
                 (process->fd_flags[fd] & MICROKERNEL_O_NONBLOCK) == 0;
  // A negative count means the host had nothing to hand over. A blocking read
  // parks until the host reports bytes with `microkernel_wake_reader`, and a
  // nonblocking one returns the usual error. A read that already has part of the
  // request behind it returns that part instead of parking.
  if (count < 0) {
    if (blocking && process->io_offset == 0) {
      process->state = MICROKERNEL_STATE_BLOCKED;
      if (fd >= 0 && fd < MICROKERNEL_FD_MAX &&
          process->fd_mode[fd] == MICROKERNEL_FD_RELAY_READ) {
        relay_wait_push(microkernel_current);
      }
      return;
    }
    if (process->io_offset > 0) {
      process->io_result = process->io_offset;
      process->io_mode = MICROKERNEL_IO_NONE;
      process->state = MICROKERNEL_STATE_RUNNABLE;
      save_image(microkernel_current);
      queue_push(microkernel_current);
      return;
    }
    process->io_result = -1;
    report_errno(MICROKERNEL_EAGAIN);
    process->io_mode = MICROKERNEL_IO_NONE;
    process->state = MICROKERNEL_STATE_RUNNABLE;
    queue_push(microkernel_current);
    return;
  }
  process->io_offset += count;
  // A blocking read fills the whole request, so a partial answer leaves it open
  // and the next turn asks for the bytes that are still missing. An end of
  // stream and a nonblocking read both return what has arrived.
  if (count > 0 && process->io_offset < process->io_count && blocking) {
    // The bytes the host wrote into the live image need a saved copy even while
    // the request stays open.
    save_image(microkernel_current);
    process->state = MICROKERNEL_STATE_RUNNABLE;
    queue_push(microkernel_current);
    return;
  }
  process->io_result = process->io_offset;
  process->io_mode = MICROKERNEL_IO_NONE;
  process->state = MICROKERNEL_STATE_RUNNABLE;
  // The host wrote the bytes into the live image, so they need a saved copy.
  save_image(microkernel_current);
  queue_push(microkernel_current);
}

int microkernel_file_read_offset(void) { return microkernel_host_file_offset; }

int microkernel_file_write_offset(void) { return microkernel_host_file_offset; }

// A remote file answer ends the call in one step. The bytes are already in the
// image, so only the descriptor offset and the result move.
void microkernel_file_read_complete(int count) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  int fd = process->io_fd;
  if (fd >= 0 && fd < MICROKERNEL_FD_MAX && count > 0) {
    process->fd_offset[fd] += count;
  }
  process->io_result = count;
  process->io_mode = MICROKERNEL_IO_NONE;
  process->state = MICROKERNEL_STATE_RUNNABLE;
  save_image(microkernel_current);
  queue_push(microkernel_current);
}

void microkernel_file_write_complete(int count) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  int fd = process->io_fd;
  if (fd >= 0 && fd < MICROKERNEL_FD_MAX && count > 0) {
    process->fd_offset[fd] += count;
    if (process->fd_offset[fd] > process->fd_file_size[fd]) {
      process->fd_file_size[fd] = process->fd_offset[fd];
    }
  }
  process->io_result = count;
  process->io_mode = MICROKERNEL_IO_NONE;
  process->state = MICROKERNEL_STATE_RUNNABLE;
  save_image(microkernel_current);
  queue_push(microkernel_current);
}

// The host calls this after it put bytes into a pipe, so a process parked on a
// relayed read can ask again.
static int wake_parked_reader(int token) {
  return relay_wait_wake(token, MICROKERNEL_IO_READ, MICROKERNEL_FD_RELAY_READ);
}

int microkernel_wake_reader(int token) {
  return wake_parked_reader(token);
}

int microkernel_relay_stalls(void) { return microkernel_state_relay_stalls; }

int microkernel_relay_wakes(void) { return microkernel_state_relay_wakes; }

void microkernel_attach_file_remote(int fd, int token, int offset, int size) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  if (fd < 0 || fd >= MICROKERNEL_FD_MAX) {
    return;
  }
  process->fd_mode[fd] = MICROKERNEL_FD_FILE_REMOTE;
  process->fd_pipe[fd] = token;
  process->fd_offset[fd] = offset;
  process->fd_file_size[fd] = size;
  process->fd_flags[fd] = 0;
  process->fd_cloexec[fd] = 0;
}

void microkernel_attach_relay_read(int fd, int token) {
  if (fd < 0 || fd >= MICROKERNEL_FD_MAX) {
    return;
  }
  microkernel_relay_read_valid[fd] = 1;
  microkernel_relay_token[fd] = token;
}

// The relay table is filled before the second instance runs its kernel, because
// the run resets the process table. kernel_run copies it into process zero.
void microkernel_attach_relay(int fd, int token) {
  if (fd < 0 || fd >= MICROKERNEL_FD_MAX) {
    return;
  }
  microkernel_relay_valid[fd] = 1;
  microkernel_relay_token[fd] = token;
}

// An exec closes every descriptor that carries the close on exec flag. The
// pipe reference count drops with it, so the other end can reach the end of the
// stream instead of waiting for a writer that no process holds.
static void close_cloexec_descriptors(int index) {
  for (int fd = 0; fd < MICROKERNEL_FD_MAX; fd++) {
    if (microkernel_processes[index].fd_mode[fd] == 0 ||
        !microkernel_processes[index].fd_cloexec[fd]) {
      continue;
    }
    close_fd(index, fd);
  }
}

static int allocate_exec_slot(void) {
  for (int slot = 0; slot < MICROKERNEL_EXEC_SLOT_COUNT; slot++) {
    if (!microkernel_exec_slots[slot].used) {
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
  microkernel_exec_slot_t *entry = &microkernel_exec_slots[slot];
  entry->process_index = index;
  entry->argument_count = microkernel_exec_argument_count;
  entry->environment_count = microkernel_exec_environment_count;
  unsigned int length = 0;
  while (microkernel_exec_path_buffer[length] != 0 &&
         length + 1 < MICROKERNEL_PATH_MAX) {
    entry->path[length] = microkernel_exec_path_buffer[length];
    length++;
  }
  entry->path[length] = 0;
  for (unsigned int byte = 0; byte < MICROKERNEL_ARGUMENT_MAX; byte++) {
    entry->argument_block[byte] = microkernel_exec_argument_block[byte];
  }
  for (int position = 0; position < entry->argument_count; position++) {
    entry->argument_storage[position] =
        entry->argument_block + (microkernel_exec_argument_storage[position] -
                                 microkernel_exec_argument_block);
  }
  for (int position = 0; position < entry->environment_count; position++) {
    entry->environment_storage[position] =
        entry->argument_block + (microkernel_exec_environment_storage[position] -
                                 microkernel_exec_argument_block);
  }
}

static void export_exec_descriptors(int index, int slot) {
  microkernel_process_t *process = &microkernel_processes[index];
  microkernel_exec_slot_t *entry = &microkernel_exec_slots[slot];
  entry->fd_count = 0;
  for (int fd = 0; fd < MICROKERNEL_FD_MAX; fd++) {
    int mode = process->fd_mode[fd];
    // A relay end goes to the host as well. A program that execs a program
    // hands the nested one the same pipe its own parent gave it, and the host
    // resolves the relay to the instance that owns the pipe.
    if (mode != MICROKERNEL_FD_READ && mode != MICROKERNEL_FD_WRITE &&
        mode != MICROKERNEL_FD_RELAY && mode != MICROKERNEL_FD_RELAY_READ &&
        mode != MICROKERNEL_FD_FILE && mode != MICROKERNEL_FD_FILE_REMOTE) {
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
    if (mode == MICROKERNEL_FD_FILE) {
      int file_index = process->fd_pipe[fd];
      entry->fd_file_size[entry->fd_count] =
          file_index >= 0 && file_index < MICROKERNEL_FILE_COUNT
              ? microkernel_files[file_index].size
              : 0;
    } else {
      entry->fd_file_size[entry->fd_count] = process->fd_file_size[fd];
    }
    entry->fd_count++;
  }
}

void microkernel_request_wait(int target, int *status, int options) {
  (void)status;
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  process->wait_active = 1;
  process->wait_target = target;
  process->wait_options = options;
  // A negative id type marks a waitpid request, which reports a status word and
  // accepts a stop only through WUNTRACED.
  process->wait_idtype = -1;
  process->wait_info = 0;
  process->wait_code = 0;
  process->wait_event_status = 0;
}

// waitid names a child by id type instead of a pid and reports into a siginfo_t.
// The request keeps the structure pointer and the option bits, and the
// completion fills the structure from the event the turn collected.
void microkernel_request_waitid(int idtype, int id, void *info,
                                    int options) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  process->wait_active = 1;
  process->wait_idtype = idtype;
  // A pid type names one child, a group type turns into the negative target the
  // collector already understands, and every other type matches every child.
  if (idtype == MICROKERNEL_P_PID) {
    process->wait_target = id;
  } else if (idtype == MICROKERNEL_P_PGID) {
    process->wait_target = -id;
  } else {
    process->wait_target = -1;
  }
  process->wait_options = options;
  process->wait_info = info;
  process->wait_code = 0;
  process->wait_event_status = 0;
}

int microkernel_wait_result(void) {
  return microkernel_processes[microkernel_current].wait_result;
}

// The structure belongs to the waiting frame and the write happens while its
// image is active. An event carries the child pid, the code and the status the
// waitid caller reads, and a call that found nothing leaves a cleared structure
// behind, which is what a WNOHANG form reports.
void microkernel_wait_info(void *info) {
  if (info == 0) {
    return;
  }
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  memset(info, 0, sizeof(siginfo_t));
  if (process->wait_result <= 0) {
    return;
  }
  siginfo_t *detail = (siginfo_t *)info;
  detail->si_signo = MICROKERNEL_SIGCHLD;
  detail->si_errno = 0;
  detail->si_code = process->wait_code;
  detail->si_pid = process->wait_result;
  detail->si_uid = 0;
  detail->si_status = process->wait_event_status;
}

// exit and _exit are rewritten into this request followed by a park the
// scheduler never resumes. The request names no process because the ramp runs
// before the first turn, so the loop applies it to the process in the window it
// is driving. Only that process ends, which is what makes a child exit leave
// its parent running while an exit in the root still ends the instance. The
// second word is the flush flag, one for `exit` and zero for `_exit`.
void microkernel_request_exit(int code, int flush) {
  microkernel_exit_code = code;
  microkernel_exit_flush = flush;
  microkernel_exit_pending = 1;
}

// A module linked through emcc has libc, so the flush is a real call. It runs
// while the exiting image is loaded, so the bytes come from that process copy
// of the stdio state and reach the host stream directly, the same way an
// unredirected printf in any process does.
static void flush_exit_stdio(void) {
  if (fflush != 0) {
    fflush((void *)0);
  }
}

// `atexit` and `__cxa_atexit` are rewritten into these two entries. The table
// belongs to the process entry, so it travels with the fork copy the same way
// the descriptor and signal tables do. A table in the libc static data would
// look per process as well, but calling into it is not possible without a
// strong reference to a libc internal, and a strong reference stops a bare
// bitcode probe from linking at all.
static int register_atexit_function(void *function, void *argument,
                                    int takesArgument) {
  microkernel_process_t *process = &microkernel_processes[microkernel_current];
  if (function == 0 || process->atexit_count >= MICROKERNEL_ATEXIT_MAX) {
    return -1;
  }
  int slot = process->atexit_count++;
  process->atexit_entries[slot].function = function;
  process->atexit_entries[slot].argument = argument;
  process->atexit_entries[slot].takes_argument = takesArgument;
  return 0;
}

int microkernel_atexit(void (*function)(void)) {
  return register_atexit_function((void *)function, (void *)0, 0);
}

int microkernel_cxa_atexit(void (*function)(void *), void *argument,
                               void *dso) {
  (void)dso;
  return register_atexit_function((void *)function, argument, 1);
}

// The handlers run newest first, the order POSIX gives a single stack of
// `atexit` and `__cxa_atexit` registrations, while the image of the exiting
// process is loaded. A handler that registers another handler adds it to the
// same table, and the loop picks it up because it reads the count each turn.
// The two call shapes are kept apart because a wasm indirect call checks the
// function type against the signature it is made with.
static void run_exit_handlers(int index) {
  microkernel_process_t *process = &microkernel_processes[index];
  while (process->atexit_count > 0) {
    int slot = process->atexit_count - 1;
    microkernel_atexit_entry_t entry = process->atexit_entries[slot];
    process->atexit_count = slot;
    process->atexit_entries[slot].function = 0;
    process->atexit_entries[slot].argument = 0;
    if (entry.takes_argument) {
      ((void (*)(void *))entry.function)(entry.argument);
    } else {
      ((void (*)(void))entry.function)();
    }
  }
}

// The acceptance probe reads the root count after a child ended, which is what
// shows the child run left the parent registrations in place. The count of the
// process in the current window would name the child instead.
int microkernel_root_atexit_count(void) {
  return microkernel_processes[0].atexit_count;
}

// The exit request is consumed in one place, so the flush and the end of the
// process cannot disagree about which name the caller used. `_exit` drops the
// table without running it, the way the C library does.
static void finish_exit(int index) {
  int flush = microkernel_exit_flush;
  microkernel_exit_flush = 0;
  if (flush) {
    run_exit_handlers(index);
    flush_exit_stdio();
  }
  microkernel_processes[index].atexit_count = 0;
  end_process(index, microkernel_exit_code);
}

// The status is handed back while the parent image is active, because the
// pointer belongs to the parent frame and the wake happens under the child.
void microkernel_wait_status(int *status) {
  // An interrupted or nonblocking wait has no child status, so the caller
  // variable stays untouched, which is what waitpid promises.
  if (status != 0 && microkernel_processes[microkernel_current].wait_result > 0) {
    *status = microkernel_processes[microkernel_current].wait_status;
  }
}

// The queue is a plain array with a head and a tail. A run that always has a
// runnable process never drains it, so the tail would walk to the end of the
// array and every later push would be dropped even though the queue is almost
// empty. The live entries move to the front when the tail reaches the end, and
// the run only loses a push when all 64 slots really hold a waiting process,
// which the eight process table cannot produce.
static void queue_push(int index) {
  if (microkernel_queue_tail >= MICROKERNEL_QUEUE_SIZE) {
    int live = microkernel_queue_tail - microkernel_queue_head;
    for (int slot = 0; slot < live; slot++) {
      microkernel_queue[slot] = microkernel_queue[microkernel_queue_head + slot];
    }
    microkernel_queue_head = 0;
    microkernel_queue_tail = live;
  }
  if (microkernel_queue_tail < MICROKERNEL_QUEUE_SIZE) {
    microkernel_queue[microkernel_queue_tail++] = index;
  }
}

static int queue_pop(void) {
  if (microkernel_queue_head >= microkernel_queue_tail) {
    return -1;
  }
  return microkernel_queue[microkernel_queue_head++];
}

static int allocate_process_slot(void) {
  for (int index = 0; index < MICROKERNEL_MAX_PROCESSES; index++) {
    if (microkernel_processes[index].state == MICROKERNEL_STATE_FREE) {
      return index;
    }
  }
  return -1;
}

static void copy_saved_image(int from_slot, int to_slot) {
  unsigned int size = microkernel_saved_size[from_slot];
  for (unsigned int byte = 0; byte < size; byte++) {
    microkernel_saved[to_slot][byte] = microkernel_saved[from_slot][byte];
  }
  microkernel_saved_size[to_slot] = size;
  unsigned int private_size = microkernel_private_saved_size[from_slot];
  for (unsigned int byte = 0; byte < private_size; byte++) {
    microkernel_private_saved[to_slot][byte] = microkernel_private_saved[from_slot][byte];
  }
  microkernel_private_saved_size[to_slot] = private_size;
  unsigned int static_size = microkernel_static_saved_size[from_slot];
  for (unsigned int byte = 0; byte < static_size; byte++) {
    microkernel_static_saved[to_slot][byte] = microkernel_static_saved[from_slot][byte];
  }
  microkernel_static_saved_size[to_slot] = static_size;
  unsigned int arena_size = microkernel_arena_saved_size[from_slot];
  for (unsigned int byte = 0; byte < arena_size; byte++) {
    microkernel_arena_saved[to_slot][byte] = microkernel_arena_saved[from_slot][byte];
  }
  microkernel_arena_saved_size[to_slot] = arena_size;
}

int microkernel_run(void *root) {
  // The root ramp runs before this call, so a pipe created there already sits
  // in process zero. Keep that descriptor table across the reset.
  int ramp_fd_mode[MICROKERNEL_FD_MAX];
  int ramp_fd_pipe[MICROKERNEL_FD_MAX];
  int ramp_fd_flags[MICROKERNEL_FD_MAX];
  int ramp_fd_cloexec[MICROKERNEL_FD_MAX];
  int ramp_fd_offset[MICROKERNEL_FD_MAX];
  int ramp_fd_file_size[MICROKERNEL_FD_MAX];
  for (int fd = 0; fd < MICROKERNEL_FD_MAX; fd++) {
    ramp_fd_mode[fd] = microkernel_processes[0].fd_mode[fd];
    ramp_fd_pipe[fd] = microkernel_processes[0].fd_pipe[fd];
    ramp_fd_flags[fd] = microkernel_processes[0].fd_flags[fd];
    ramp_fd_cloexec[fd] = microkernel_processes[0].fd_cloexec[fd];
    ramp_fd_offset[fd] = microkernel_processes[0].fd_offset[fd];
    ramp_fd_file_size[fd] = microkernel_processes[0].fd_file_size[fd];
  }
  // The ramp can park on a read or a write before this call, because a program
  // whose first call is one of them suspends there. The request belongs to
  // process zero and lives in the shared table, so it has to survive the reset
  // the same way the ramp descriptor table does. A program that starts with a
  // program stage would otherwise lose its first write.
  int ramp_io_mode = microkernel_processes[0].io_mode;
  int ramp_io_fd = microkernel_processes[0].io_fd;
  void *ramp_io_buffer = microkernel_processes[0].io_buffer;
  int ramp_io_count = microkernel_processes[0].io_count;
  int ramp_io_offset = microkernel_processes[0].io_offset;
  int ramp_io_result = microkernel_processes[0].io_result;
  int ramp_io_timeout = microkernel_processes[0].io_timeout;
  void *ramp_io_read_set = microkernel_processes[0].io_read_set;
  void *ramp_io_write_set = microkernel_processes[0].io_write_set;
  void *ramp_io_except_set = microkernel_processes[0].io_except_set;
  void *ramp_io_timeout_pointer = microkernel_processes[0].io_timeout_pointer;
  unsigned long long ramp_signal_wait_set = microkernel_processes[0].signal_wait_set;
  void *ramp_signal_wait_number = microkernel_processes[0].signal_wait_number;
  void *ramp_signal_wait_info = microkernel_processes[0].signal_wait_info;
  const void *ramp_signal_wait_timeout =
      microkernel_processes[0].signal_wait_timeout;
  int ramp_signal_wait_kind = microkernel_processes[0].signal_wait_kind;
  int ramp_signal_wait_result = microkernel_processes[0].signal_wait_result;
  long long ramp_wait_deadline = microkernel_processes[0].wait_deadline;
  int ramp_wait_timed = microkernel_processes[0].wait_timed;
  // A handler installed before the first turn belongs to process zero too. The
  // reset clears every table, so the ramp table has to be carried across like
  // the descriptors and the pending request.
  void *ramp_signal_handler[MICROKERNEL_SIGNAL_SLOTS];
  unsigned long long ramp_signal_handler_mask[MICROKERNEL_SIGNAL_SLOTS];
  int ramp_signal_flags[MICROKERNEL_SIGNAL_SLOTS];
  for (int number = 0; number < MICROKERNEL_SIGNAL_SLOTS; number++) {
    ramp_signal_handler[number] = microkernel_processes[0].signal_handler[number];
    ramp_signal_handler_mask[number] =
        microkernel_processes[0].signal_handler_mask[number];
    ramp_signal_flags[number] = microkernel_processes[0].signal_flags[number];
  }
  unsigned int ramp_signal_blocked = microkernel_processes[0].signal_blocked;
  // A program that registers an exit handler before the first turn registers it
  // in process zero, which the reset below clears.
  int ramp_atexit_count = microkernel_processes[0].atexit_count;
  microkernel_atexit_entry_t ramp_atexit_entries[MICROKERNEL_ATEXIT_MAX];
  for (int slot = 0; slot < ramp_atexit_count; slot++) {
    ramp_atexit_entries[slot] = microkernel_processes[0].atexit_entries[slot];
  }
  for (int index = 0; index < MICROKERNEL_MAX_PROCESSES; index++) {
    microkernel_processes[index].state = MICROKERNEL_STATE_FREE;
    microkernel_processes[index].slot = index;
    microkernel_processes[index].exit_code = 0;
    microkernel_processes[index].pgid = 0;
    microkernel_processes[index].session = 0;
    microkernel_processes[index].wait_active = 0;
    microkernel_processes[index].wait_target = 0;
    microkernel_processes[index].wait_options = 0;
    microkernel_processes[index].wait_result = 0;
    microkernel_processes[index].wait_status = 0;
    microkernel_processes[index].wait_idtype = -1;
    microkernel_processes[index].wait_info = 0;
    microkernel_processes[index].wait_code = 0;
    microkernel_processes[index].wait_event_status = 0;
    microkernel_processes[index].stop_signal = 0;
    microkernel_processes[index].stop_pending = 0;
    microkernel_processes[index].continue_pending = 0;
    microkernel_processes[index].exit_signal = 0;
    microkernel_processes[index].io_mode = MICROKERNEL_IO_NONE;
    microkernel_processes[index].io_result = 0;
    microkernel_processes[index].signal_pending = 0;
    microkernel_processes[index].signal_blocked = 0;
    for (int number = 0; number < MICROKERNEL_SIGNAL_SLOTS; number++) {
      microkernel_processes[index].signal_handler[number] = (void *)MICROKERNEL_SIG_DFL;
      microkernel_processes[index].signal_handler_mask[number] = 0;
      microkernel_processes[index].signal_flags[number] = 0;
    }
    microkernel_processes[index].signal_queue_count = 0;
    microkernel_processes[index].signal_saved_blocked = 0;
    microkernel_processes[index].signal_wait_set = 0;
    microkernel_processes[index].signal_wait_number = 0;
    microkernel_processes[index].signal_wait_info = 0;
    microkernel_processes[index].signal_wait_timeout = 0;
    microkernel_processes[index].signal_wait_kind = 0;
    microkernel_processes[index].signal_wait_result = -1;
    microkernel_processes[index].signal_frame.magic = 0;
    microkernel_processes[index].sigreturn_pending = 0;
    microkernel_processes[index].wait_deadline = 0;
    microkernel_processes[index].wait_timed = 0;
    microkernel_processes[index].atexit_count = 0;
    for (int fd = 0; fd < MICROKERNEL_FD_MAX; fd++) {
      microkernel_processes[index].fd_mode[fd] = 0;
      microkernel_processes[index].fd_pipe[fd] = 0;
      microkernel_processes[index].fd_flags[fd] = 0;
      microkernel_processes[index].fd_cloexec[fd] = 0;
      microkernel_processes[index].fd_offset[fd] = 0;
      microkernel_processes[index].fd_file_size[fd] = 0;
    }
  }
  for (int index = 0; index < MICROKERNEL_PIPE_COUNT; index++) {
    if (microkernel_pipes[index].readers == 0 &&
        microkernel_pipes[index].writers == 0) {
      microkernel_pipes[index].used = 0;
    }
  }
  for (int fd = 0; fd < MICROKERNEL_FD_MAX; fd++) {
    microkernel_processes[0].fd_mode[fd] = ramp_fd_mode[fd];
    microkernel_processes[0].fd_pipe[fd] = ramp_fd_pipe[fd];
    microkernel_processes[0].fd_flags[fd] = ramp_fd_flags[fd];
    microkernel_processes[0].fd_cloexec[fd] = ramp_fd_cloexec[fd];
    microkernel_processes[0].fd_offset[fd] = ramp_fd_offset[fd];
    microkernel_processes[0].fd_file_size[fd] = ramp_fd_file_size[fd];
  }
  if (ramp_io_mode != MICROKERNEL_IO_NONE) {
    microkernel_processes[0].io_mode = ramp_io_mode;
    microkernel_processes[0].io_fd = ramp_io_fd;
    microkernel_processes[0].io_buffer = ramp_io_buffer;
    microkernel_processes[0].io_count = ramp_io_count;
    microkernel_processes[0].io_offset = ramp_io_offset;
    microkernel_processes[0].io_result = ramp_io_result;
    microkernel_processes[0].io_timeout = ramp_io_timeout;
    microkernel_processes[0].io_read_set = ramp_io_read_set;
    microkernel_processes[0].io_write_set = ramp_io_write_set;
    microkernel_processes[0].io_except_set = ramp_io_except_set;
    microkernel_processes[0].io_timeout_pointer = ramp_io_timeout_pointer;
    microkernel_processes[0].signal_wait_set = ramp_signal_wait_set;
    microkernel_processes[0].signal_wait_number = ramp_signal_wait_number;
    microkernel_processes[0].signal_wait_info = ramp_signal_wait_info;
    microkernel_processes[0].signal_wait_timeout = ramp_signal_wait_timeout;
    microkernel_processes[0].signal_wait_kind = ramp_signal_wait_kind;
    microkernel_processes[0].signal_wait_result = ramp_signal_wait_result;
    microkernel_processes[0].wait_deadline = ramp_wait_deadline;
    microkernel_processes[0].wait_timed = ramp_wait_timed;
  }
  for (int number = 0; number < MICROKERNEL_SIGNAL_SLOTS; number++) {
    microkernel_processes[0].signal_handler[number] = ramp_signal_handler[number];
    microkernel_processes[0].signal_handler_mask[number] =
        ramp_signal_handler_mask[number];
    microkernel_processes[0].signal_flags[number] = ramp_signal_flags[number];
  }
  microkernel_processes[0].signal_blocked = ramp_signal_blocked;
  microkernel_processes[0].atexit_count = ramp_atexit_count;
  for (int slot = 0; slot < ramp_atexit_count; slot++) {
    microkernel_processes[0].atexit_entries[slot] = ramp_atexit_entries[slot];
  }
  microkernel_queue_head = 0;
  microkernel_queue_tail = 0;
  microkernel_relay_wait_head = 0;
  microkernel_relay_wait_length = 0;
  microkernel_state_relay_stalls = 0;
  microkernel_state_relay_wakes = 0;
  microkernel_host_reader_mask = 0;
  microkernel_state_host_wake_count = 0;
  microkernel_next_pid = 2;
  microkernel_current = 0;
  microkernel_exec_current_slot = MICROKERNEL_NO_EXEC;
  microkernel_state_exec_slot_peak = 0;
  for (int slot = 0; slot < MICROKERNEL_EXEC_SLOT_COUNT; slot++) {
    microkernel_exec_slots[slot].used = 0;
  }
  microkernel_state_debug_waits = 0;
  microkernel_debug_arena_refused = 0;
  microkernel_state_root_result_word = 0;
  microkernel_remote_signal_pending = 0;
  microkernel_state_remote_signal_pid = 0;
  microkernel_state_remote_signal_number = 0;
  microkernel_private_total = 0;
  for (unsigned int index = 0; index < microkernel_private_region_count; index++) {
    microkernel_private_total += microkernel_state_private_regions[index].size;
  }
  if (microkernel_private_total > MICROKERNEL_PRIVATE_MAX) {
    microkernel_debug_private_overflow = 1;
  }
  build_static_gaps();

  microkernel_processes[0].pid = 1;
  microkernel_processes[0].parent_pid = 0;
  // The root starts as the leader of its own group and session, which is what a
  // shell expects when it reads getpgrp and getsid on the first process.
  microkernel_processes[0].pgid = 1;
  microkernel_processes[0].session = 1;
  microkernel_processes[0].state = MICROKERNEL_STATE_RUNNABLE;
  microkernel_processes[0].depth = 1;
  microkernel_processes[0].max_depth = 1;
  microkernel_processes[0].stack[0] = root;
  for (int fd = 0; fd < MICROKERNEL_FD_MAX; fd++) {
    if (microkernel_relay_valid[fd]) {
      microkernel_processes[0].fd_mode[fd] = MICROKERNEL_FD_RELAY;
      microkernel_processes[0].fd_pipe[fd] = microkernel_relay_token[fd];
    }
    if (microkernel_relay_read_valid[fd]) {
      microkernel_processes[0].fd_mode[fd] = MICROKERNEL_FD_RELAY_READ;
      microkernel_processes[0].fd_pipe[fd] = microkernel_relay_token[fd];
    }
  }

  // The root ramp already ran to its first suspend, so a child frame may be
  // waiting. It goes on top of the parent and runs first.
  void *firstChild = forkable_frame_child(root);
  if (firstChild != 0 && microkernel_processes[0].depth < MICROKERNEL_MAX_DEPTH) {
    microkernel_processes[0].stack[microkernel_processes[0].depth++] = firstChild;
    microkernel_processes[0].max_depth = microkernel_processes[0].depth;
  }

  save_image(0);
  queue_push(0);
  microkernel_state_run_status = MICROKERNEL_RUN_DONE;
  microkernel_turn_budget = -1;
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
  int readers = (int)((polled >> MICROKERNEL_WAKE_READER_SHIFT) & 0xff);
  int writers = (int)((polled >> MICROKERNEL_WAKE_WRITER_SHIFT) & 0xff);
  for (int pipe = 0; pipe < MICROKERNEL_PIPE_COUNT; pipe++) {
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
  for (int index = 0; index < MICROKERNEL_MAX_PROCESSES; index++) {
    if (microkernel_processes[index].state == MICROKERNEL_STATE_RUNNABLE) {
      count++;
    }
  }
  return count;
}

// A run whose only live processes are parked on a deadline would otherwise end
// and hand control back with the timeout unresolved. The kernel waits here for
// the earliest deadline instead, taking a host answer on every pass so a wake
// still wins over the clock, and then queues every process whose limit passed.
// A build with the sleep hook asks the embedder for the remaining time, so the
// thread is off the clock until the timer fires and the loop makes one pass. A
// build without it keeps the spin, because a copied frame has no other way to
// wait. A module without a clock keeps the park.
static int wait_for_expired_deadline(void) {
  long long earliest = 0;
  int waiting = 0;
  for (int index = 0; index < MICROKERNEL_MAX_PROCESSES; index++) {
    microkernel_process_t *process = &microkernel_processes[index];
    if (process->state != MICROKERNEL_STATE_BLOCKED || !process->wait_timed ||
        process->wait_deadline == 0) {
      continue;
    }
    if (!waiting || process->wait_deadline < earliest) {
      earliest = process->wait_deadline;
    }
    waiting = 1;
  }
  if (!waiting) {
    return 0;
  }
  microkernel_debug_wait_passes = 0;
  microkernel_debug_sleep_calls = 0;
  microkernel_debug_sleep_milliseconds = 0;
  for (;;) {
    microkernel_debug_wait_passes++;
    apply_poll_answer(poll_host_signal());
    if (count_runnable() > 0) {
      return 1;
    }
    long long now = wait_clock_milliseconds();
    if (now < 0) {
      return 0;
    }
    if (now >= earliest) {
      break;
    }
    // One sleep for the whole remaining span. The embedder can cut it short
    // when a wake arrives, and the next pass re-reads the clock either way, so
    // a short sleep only costs one more pass.
    sleep_host_milliseconds((int)(earliest - now));
  }
  int moved = 0;
  for (int index = 0; index < MICROKERNEL_MAX_PROCESSES; index++) {
    microkernel_process_t *process = &microkernel_processes[index];
    if (process->state != MICROKERNEL_STATE_BLOCKED || !process->wait_timed) {
      continue;
    }
    if (!wait_deadline_reached(process)) {
      continue;
    }
    process->state = MICROKERNEL_STATE_RUNNABLE;
    queue_push(index);
    moved = 1;
  }
  return moved;
}

// A run that ends with every live process parked still asks the host once. An
// answer that moves something lets the run continue inside the same call, so a
// host does not have to resume again for a wake it already sent. The retry count
// keeps a host that answers without effect from spinning here.
static int drive_turns(void) {
  for (int attempt = 0; attempt < 8; attempt++) {
    int exit_code = run_turns();
    if (microkernel_state_run_status != MICROKERNEL_RUN_BLOCKED) {
      return exit_code;
    }
    apply_poll_answer(poll_host_signal());
    if (count_runnable() == 0) {
      return exit_code;
    }
    microkernel_state_run_status = MICROKERNEL_RUN_DONE;
    microkernel_turn_budget = -1;
  }
  return microkernel_processes[0].exit_code;
}

static int run_turns(void) {
  int window = -1;
  for (;;) {
    window = queue_pop();
    if (window < 0) {
      // Nothing is runnable. A process parked on a deadline gets one more turn
      // once the limit passes, so the wait reports its timeout instead of the
      // run ending with every process parked.
      if (wait_for_expired_deadline()) {
        continue;
      }
      break;
    }
    // A step run hands control back between turns, so the host can deliver a
    // signal into an instance that is in the middle of its own run.
    if (microkernel_turn_budget == 0) {
      microkernel_queue_head--;
      microkernel_state_run_status = MICROKERNEL_RUN_STEP;
      break;
    }
    if (microkernel_turn_budget > 0) {
      microkernel_turn_budget--;
    }
    // A module that can ask JavaScript for work takes one answer per turn, and
    // that answer reaches two processes and every pipe at once.
    apply_poll_answer(poll_host_signal());
    microkernel_process_t *process = &microkernel_processes[window];
    if (process->state != MICROKERNEL_STATE_RUNNABLE) {
      continue;
    }
    microkernel_current = window;
    load_image(window);

    // An exit reached the kernel from the ramp, which runs before the first
    // turn. The request names no process, so it lands on the one in the window.
    if (microkernel_exit_pending) {
      microkernel_exit_pending = 0;
      finish_exit(window);
      continue;
    }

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
      if (process->depth >= MICROKERNEL_MAX_DEPTH) {
        microkernel_debug_depth_overflow = 1;
        process->exit_code = -1;
        process->state = MICROKERNEL_STATE_EXITED;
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
    // A frame that raised a wait request from its ramp has not reached the
    // wait handling below, and resuming it here would run the wait
    // continuation before wait_result is set. The request is handled later in
    // this turn, or the process blocks until a child reports.
    if (!microkernel_fork_pending && !process->wait_active &&
        !forkable_frame_done(frame) &&
        process->io_mode == MICROKERNEL_IO_NONE) {
      forkable_frame_resume(frame);
      // An exit from inside the frame leaves the park in place and the request
      // pending. The process ends here, so no image is saved and no later turn
      // resumes the parked frame.
      if (microkernel_exit_pending) {
        microkernel_exit_pending = 0;
        finish_exit(window);
        continue;
      }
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
    if (microkernel_remote_signal_pending) {
      microkernel_remote_signal_pending = 0;
      queue_push(window);
      microkernel_state_run_status = MICROKERNEL_RUN_HOST_SIGNAL;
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
        if (process->depth >= MICROKERNEL_MAX_DEPTH) {
          microkernel_debug_depth_overflow = 1;
          process->exit_code = -1;
          process->state = MICROKERNEL_STATE_EXITED;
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
    if (microkernel_exec_path_pending) {
      microkernel_exec_path_pending = 0;
      microkernel_state_debug_execs++;
      // A request that did not fit the kernel buffers is refused before the
      // host is asked to start anything.
      if (microkernel_exec_overflow) {
        process->exit_code = -1;
        process->state = MICROKERNEL_STATE_EXITED;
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
        process->state = MICROKERNEL_STATE_EXITED;
        wake_waiting_parent(process->parent_pid);
        continue;
      }
      microkernel_exec_slots[slot].used = 1;
      fill_exec_slot(slot, window);
      export_exec_descriptors(window, slot);
      microkernel_exec_current_slot = slot;
      int used_now = 0;
      for (int index = 0; index < MICROKERNEL_EXEC_SLOT_COUNT; index++) {
        if (microkernel_exec_slots[index].used) {
          used_now++;
        }
      }
      if (used_now > microkernel_state_exec_slot_peak) {
        microkernel_state_exec_slot_peak = used_now;
      }
      process->state = MICROKERNEL_STATE_EXEC;
      microkernel_state_run_status = MICROKERNEL_RUN_EXEC;
      break;
    }

    if (microkernel_exec_pending) {
      microkernel_exec_pending = 0;
      microkernel_state_debug_execs++;
      if (!microkernel_pristine_valid) {
        process->exit_code = -1;
        process->state = MICROKERNEL_STATE_EXITED;
        wake_waiting_parent(process->parent_pid);
        continue;
      }
      close_cloexec_descriptors(window);
      memcpy(microkernel_active, microkernel_pristine, MICROKERNEL_IMAGE_SIZE);
      microkernel_active_offset = microkernel_pristine_offset;
      load_private(MICROKERNEL_PRISTINE_SLOT);
      load_libc_state(MICROKERNEL_PRISTINE_SLOT);
      void *new_root = microkernel_exec_entry(0);
      process->depth = 1;
      process->max_depth = 1;
      process->stack[0] = new_root;
      // The program image is replaced, so a registration made by the program
      // that called exec has no function left to run.
      process->atexit_count = 0;
      // An exec resets every caught signal to its default action. The signal
      // mask is kept, the same way a real exec keeps it, and a signal that was
      // pending is dropped with the image that was waiting for it.
      process->signal_queue_count = 0;
      process->signal_pending = 0;
      for (int number = 0; number < MICROKERNEL_SIGNAL_SLOTS; number++) {
        process->signal_handler[number] = (void *)MICROKERNEL_SIG_DFL;
        process->signal_handler_mask[number] = 0;
        process->signal_flags[number] = 0;
      }
      save_image(window);
      queue_push(window);
      continue;
    }

    // sigwait resolves here, in the image of the waiting process, because the
    // output pointers and the set belong to it. A call that finds nothing in
    // the set parks, and record_signal makes it runnable when a matching signal
    // is recorded. sigtimedwait is the one form with a limit. A zero timeout
    // checks once and reports EAGAIN, a null timeout waits like sigwait, and a
    // positive timeout records a deadline that the turn behind it completes.
    if (process->io_mode == MICROKERNEL_IO_SIGWAIT) {
      microkernel_signal_instance_t taken;
      int number = take_waited_signal(process, &taken);
      if (number != 0) {
        if (process->signal_wait_number != 0) {
          *(int *)process->signal_wait_number = number;
        }
        if (process->signal_wait_info != 0) {
          fill_signal_info(&taken, process->signal_wait_info);
        }
        process->signal_wait_result =
            process->signal_wait_kind != 0 ? number : 0;
        process->wait_timed = 0;
        process->wait_deadline = 0;
        process->io_mode = MICROKERNEL_IO_NONE;
        process->state = MICROKERNEL_STATE_RUNNABLE;
        save_image(window);
        queue_push(window);
        continue;
      }
      if (process->signal_wait_kind == MICROKERNEL_SIGWAIT_TIMED) {
        long long limit =
            timespec_timeout_milliseconds(process->signal_wait_timeout);
        if (limit == 0 || wait_deadline_reached(process)) {
          process->signal_wait_result = -1;
          process->wait_timed = 0;
          process->wait_deadline = 0;
          process->io_mode = MICROKERNEL_IO_NONE;
          process->state = MICROKERNEL_STATE_RUNNABLE;
          report_errno(MICROKERNEL_EAGAIN);
          save_image(window);
          queue_push(window);
          continue;
        }
        if (limit > 0 && !process->wait_timed) {
          wait_deadline_start(process, limit);
        }
      }
      process->state = MICROKERNEL_STATE_BLOCKED;
      continue;
    }

    // sigsuspend waits for a signal and nothing else, so the turn parks the
    // process until send_signal makes it runnable again.
    if (process->io_mode == MICROKERNEL_IO_SUSPEND) {
      process->state = MICROKERNEL_STATE_BLOCKED;
      continue;
    }

    if (process->io_mode == MICROKERNEL_IO_POLL) {
      unsigned char *table = (unsigned char *)process->io_buffer;
      int ready = 0;
      for (int entry = 0; entry < process->io_count; entry++) {
        unsigned char *slot = table + entry * MICROKERNEL_POLLFD_SIZE;
        int fd = 0;
        short events = 0;
        short revents = 0;
        memcpy(&fd, slot, sizeof fd);
        memcpy(&events, slot + 4, sizeof events);
        if (fd >= 0) {
          if ((events & MICROKERNEL_POLLIN) != 0) {
            if (fd_read_ready(window, fd)) {
              revents = (short)(revents | MICROKERNEL_POLLIN);
            }
            if (fd < MICROKERNEL_FD_MAX &&
                process->fd_mode[fd] == MICROKERNEL_FD_READ) {
              microkernel_pipe_t *pipe = &microkernel_pipes[process->fd_pipe[fd]];
              if (pipe->writers == 0) {
                revents = (short)(revents | MICROKERNEL_POLLHUP);
              }
            }
          }
          if ((events & MICROKERNEL_POLLOUT) != 0 && fd_write_ready(window, fd)) {
            revents = (short)(revents | MICROKERNEL_POLLOUT);
          }
        }
        if (revents != 0) {
          ready++;
        }
        memcpy(slot + 6, &revents, sizeof revents);
      }
      // A timeout is measured with the same clock sigtimedwait uses. A call
      // that finds nothing and has no limit parks until a descriptor changes,
      // and one whose limit has passed reports zero events.
      if (ready > 0 || process->io_timeout == 0) {
        process->io_result = ready;
        process->wait_timed = 0;
        process->wait_deadline = 0;
        process->io_mode = MICROKERNEL_IO_NONE;
        save_image(window);
        queue_push(window);
        continue;
      }
      long long limit = poll_timeout_milliseconds(process->io_timeout);
      if (limit > 0 && !process->wait_timed) {
        wait_deadline_start(process, limit);
      }
      if (wait_deadline_reached(process)) {
        process->io_result = 0;
        process->wait_timed = 0;
        process->wait_deadline = 0;
        process->io_mode = MICROKERNEL_IO_NONE;
        save_image(window);
        queue_push(window);
        continue;
      }
      process->state = MICROKERNEL_STATE_BLOCKED;
      continue;
    }

    if (process->io_mode == MICROKERNEL_IO_SELECT) {
      unsigned char *sets[3];
      sets[0] = (unsigned char *)process->io_read_set;
      sets[1] = (unsigned char *)process->io_write_set;
      sets[2] = (unsigned char *)process->io_except_set;
      int count = process->io_count;
      if (count > MICROKERNEL_FD_MAX) {
        count = MICROKERNEL_FD_MAX;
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
      // The timeval is converted once, and the deadline is measured with the
      // clock poll and sigtimedwait also use. A call with no limit parks until
      // a descriptor changes, and one whose limit has passed reports nothing
      // ready with every bit cleared, which is what a real timeout returns.
      long long limit = timeval_timeout_milliseconds(process->io_timeout_pointer);
      if (ready == 0 && limit != 0) {
        if (limit > 0 && !process->wait_timed) {
          wait_deadline_start(process, limit);
        }
        if (!wait_deadline_reached(process)) {
          process->state = MICROKERNEL_STATE_BLOCKED;
          continue;
        }
      }
      process->wait_timed = 0;
      process->wait_deadline = 0;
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
      process->io_mode = MICROKERNEL_IO_NONE;
      save_image(window);
      queue_push(window);
      continue;
    }

    // A name is resolved against the table of the instance that owns it. The
    // caller's own table comes first, because a name that program created is
    // private to it. A miss in a program that another instance started goes to
    // the host, which walks the chain of ancestors.
    if (process->io_mode == MICROKERNEL_IO_OPEN) {
      const char *path = (const char *)process->io_buffer;
      if (!microkernel_host_names || find_file_slot(path) >= 0) {
        process->io_result = open_local(process, path, process->io_flags);
        process->io_mode = MICROKERNEL_IO_NONE;
        queue_push(window);
        continue;
      }
      copy_host_name(path);
      microkernel_host_open_flags = process->io_flags;
      process->state = MICROKERNEL_STATE_IO;
      microkernel_state_run_status = MICROKERNEL_RUN_HOST_OPEN;
      break;
    }

    if (process->io_mode == MICROKERNEL_IO_UNLINK) {
      const char *path = (const char *)process->io_buffer;
      // A name this program created is removed here. A name an ancestor
      // created is removed by that ancestor, through the host.
      int result = unlink_local(path);
      if (result == 0 || !microkernel_host_names) {
        process->io_result = result;
        process->io_mode = MICROKERNEL_IO_NONE;
        queue_push(window);
        continue;
      }
      copy_host_name(path);
      process->state = MICROKERNEL_STATE_IO;
      microkernel_state_run_status = MICROKERNEL_RUN_HOST_UNLINK;
      break;
    }

    if (process->io_mode == MICROKERNEL_IO_READ) {
      int fd = process->io_fd;
      int mode = (fd >= 0 && fd < MICROKERNEL_FD_MAX) ? process->fd_mode[fd] : 0;
      if (mode == MICROKERNEL_FD_RELAY_READ) {
        // The bytes sit in the pipe in the first instance, so the host copies
        // them into this image and reports how many it took.
        microkernel_host_read_fd = fd;
        microkernel_host_read_token = process->fd_pipe[fd];
        microkernel_host_read_buffer =
            (unsigned char *)process->io_buffer + process->io_offset;
        microkernel_host_read_size = process->io_count - process->io_offset;
        process->state = MICROKERNEL_STATE_IO;
        microkernel_state_run_status = MICROKERNEL_RUN_HOST_READ;
        break;
      }
      if (mode == MICROKERNEL_FD_FILE_REMOTE) {
        // The bytes sit in the instance that opened the file. The host reads
        // them at the descriptor offset and hands the count back, and this
        // instance never sees the slot itself.
        microkernel_host_read_fd = fd;
        microkernel_host_read_token = process->fd_pipe[fd];
        microkernel_host_read_buffer =
            (unsigned char *)process->io_buffer + process->io_offset;
        microkernel_host_read_size = process->io_count - process->io_offset;
        microkernel_host_file_offset = process->fd_offset[fd];
        process->state = MICROKERNEL_STATE_IO;
        microkernel_state_run_status = MICROKERNEL_RUN_HOST_FILE_READ;
        break;
      }
      if (mode == MICROKERNEL_FD_FILE) {
        read_file_bytes(process, fd);
        save_image(window);
        queue_push(window);
        continue;
      }
      if (mode != MICROKERNEL_FD_READ) {
        process->io_result = -1;
        process->io_mode = MICROKERNEL_IO_NONE;
        queue_push(window);
        continue;
      }
      int pipe_index = process->fd_pipe[fd];
      microkernel_pipe_t *pipe = &microkernel_pipes[pipe_index];
      if (pipe->count > 0) {
        int take = process->io_count < pipe->count ? process->io_count
                                                   : pipe->count;
        unsigned char *target = (unsigned char *)process->io_buffer;
        for (int byte = 0; byte < take; byte++) {
          target[byte] =
              pipe->data[(pipe->start + byte) % MICROKERNEL_PIPE_SIZE];
        }
        pipe->start = (pipe->start + take) % MICROKERNEL_PIPE_SIZE;
        pipe->count -= take;
        process->io_result = take;
        process->io_mode = MICROKERNEL_IO_NONE;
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
        process->io_mode = MICROKERNEL_IO_NONE;
        queue_push(window);
        continue;
      }
      if ((process->fd_flags[fd] & MICROKERNEL_O_NONBLOCK) != 0) {
        process->io_result = -1;
        process->io_mode = MICROKERNEL_IO_NONE;
        queue_push(window);
        continue;
      }
      process->state = MICROKERNEL_STATE_BLOCKED;
      continue;
    }

    if (process->io_mode == MICROKERNEL_IO_WRITE) {
      int fd = process->io_fd;
      int mode = (fd >= 0 && fd < MICROKERNEL_FD_MAX) ? process->fd_mode[fd] : 0;
      if (mode == MICROKERNEL_FD_RELAY) {
        // The descriptor belongs to a pipe in the first instance. Hand the
        // bytes to the host, which forwards them and resumes this process.
        microkernel_host_write_fd = fd;
        microkernel_host_write_token = process->fd_pipe[fd];
        microkernel_host_write_buffer =
            (const unsigned char *)process->io_buffer + process->io_offset;
        // The host copies the bytes into the staging buffer before it forwards
        // them, so it never gets a size the staging buffer cannot hold.
        microkernel_host_write_size = process->io_count - process->io_offset;
        if (microkernel_host_write_size > MICROKERNEL_PIPE_SIZE) {
          microkernel_host_write_size = MICROKERNEL_PIPE_SIZE;
        }
        process->state = MICROKERNEL_STATE_IO;
        microkernel_state_run_status = MICROKERNEL_RUN_HOST_WRITE;
        break;
      }
      if (mode == MICROKERNEL_FD_FILE_REMOTE) {
        microkernel_host_write_fd = fd;
        microkernel_host_write_token = process->fd_pipe[fd];
        microkernel_host_write_buffer =
            (const unsigned char *)process->io_buffer + process->io_offset;
        microkernel_host_write_size = process->io_count - process->io_offset;
        if (microkernel_host_write_size > MICROKERNEL_PIPE_SIZE) {
          microkernel_host_write_size = MICROKERNEL_PIPE_SIZE;
        }
        microkernel_host_file_offset = process->fd_offset[fd];
        process->state = MICROKERNEL_STATE_IO;
        microkernel_state_run_status = MICROKERNEL_RUN_HOST_FILE_WRITE;
        break;
      }
      if (mode == MICROKERNEL_FD_FILE) {
        write_file_bytes(process, fd);
        save_image(window);
        queue_push(window);
        continue;
      }
      if (mode != MICROKERNEL_FD_WRITE) {
        process->io_result = -1;
        process->io_mode = MICROKERNEL_IO_NONE;
        queue_push(window);
        continue;
      }
      int pipe_index = process->fd_pipe[fd];
      microkernel_pipe_t *pipe = &microkernel_pipes[pipe_index];
      // A pipe with no reader is broken even when its buffer has room, so this
      // check comes before the space check.
      if (pipe->readers == 0) {
        void *handler = process->signal_handler[MICROKERNEL_SIGPIPE];
        if (handler != (void *)MICROKERNEL_SIG_DFL) {
          // An ignored signal and an installed handler both leave the write
          // with minus one. A handler is queued and runs at the next turn.
          process->io_result = -1;
          process->io_mode = MICROKERNEL_IO_NONE;
          report_errno(MICROKERNEL_EPIPE);
          if (handler != (void *)MICROKERNEL_SIG_IGN) {
            record_signal(window, MICROKERNEL_SIGPIPE, 0, SI_USER, 0);
          }
          queue_push(window);
          continue;
        }
        // The default action of SIGPIPE ends the process before the write
        // returns. The parent reads 141 as the status byte.
        end_process_with_signal(window, MICROKERNEL_SIGPIPE);
        continue;
      }
      int space = MICROKERNEL_PIPE_SIZE - pipe->count;
      int remaining = process->io_count - process->io_offset;
      if (space > 0) {
        int take = remaining < space ? remaining : space;
        const unsigned char *source =
            (const unsigned char *)process->io_buffer + process->io_offset;
        for (int byte = 0; byte < take; byte++) {
          pipe->data[(pipe->start + pipe->count) % MICROKERNEL_PIPE_SIZE] =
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
            (process->fd_flags[fd] & MICROKERNEL_O_NONBLOCK) != 0) {
          process->io_result = process->io_offset;
          process->io_mode = MICROKERNEL_IO_NONE;
          queue_push(window);
          continue;
        }
        process->state = MICROKERNEL_STATE_BLOCKED;
        continue;
      }
      if ((process->fd_flags[fd] & MICROKERNEL_O_NONBLOCK) != 0) {
        process->io_result = process->io_offset > 0 ? process->io_offset : -1;
        process->io_mode = MICROKERNEL_IO_NONE;
        queue_push(window);
        continue;
      }
      process->state = MICROKERNEL_STATE_BLOCKED;
      continue;
    }

    if (process->wait_active) {
      // WNOWAIT reports an exit without taking it, so the slot and the event
      // stay in place for the next call.
      int consume = (process->wait_options & MICROKERNEL_WNOWAIT) == 0;
      int found = collect_child_event(process, consume);
      if (found != 0) {
        process->wait_result = found;
        process->wait_active = 0;
        queue_push(window);
        continue;
      }
      if (count_waitable_children(process) == 0) {
        process->wait_result = -1;
        process->wait_active = 0;
        report_errno(MICROKERNEL_ECHILD);
        // The image was saved before the errno write, so the resume would load
        // the old value back over it.
        save_image(window);
        queue_push(window);
        continue;
      }
      // WNOHANG never blocks, it reports that nothing has exited yet.
      if ((process->wait_options & MICROKERNEL_WNOHANG) != 0) {
        process->wait_result = 0;
        process->wait_active = 0;
        queue_push(window);
        continue;
      }
      process->state = MICROKERNEL_STATE_BLOCKED;
      microkernel_state_debug_waits++;
      continue;
    }

    if (forkable_frame_done(frame)) {
      process->depth--;
      if (process->depth == 0) {
        // The frame packed the whole return value into one 64 bit cell, and a
        // root that returns an i64 or a double has its high half there. The
        // word is kept for the probe, because the status alone cannot tell a
        // full width return from its low half, and the run result is the low
        // 32 bits of it, the width a wasm value has. A probe that packs several
        // numbers into its return value keeps all of them.
        microkernel_state_root_result_word = forkable_frame_result_wide(frame);
        process->exit_code = (int)microkernel_state_root_result_word;
        // A C program that returns from main leaves through exit, and the
        // stdio streams of this process are still the loaded image here. The
        // buffer would otherwise disappear with the image when the parent is
        // loaded again, which is the case a fork child hits.
        flush_exit_stdio();
        close_all_fds(window);
        process->state = MICROKERNEL_STATE_EXITED;
        wake_waiting_parent(process->parent_pid);
        // A program whose top frame returns ends like a process that calls
        // exit, so the parent gets the same SIGCHLD a lowered exit raises.
        notify_child_exit(window, 0);
        continue;
      }
      queue_push(window);
      continue;
    }

    if (microkernel_fork_pending) {
      microkernel_fork_pending = 0;
      microkernel_state_debug_pending++;
      // The child gets its own heap from the arena copy. A break past the
      // stride would stop the copy in the middle of the heap and leave both
      // processes writing the same bytes above it, so the call reports ENOMEM
      // and the caller keeps running with a failed fork.
      if (arena_size() > MICROKERNEL_ARENA_MAX) {
        process->fork_result = -1;
        microkernel_debug_arena_refused++;
        report_errno(MICROKERNEL_ENOMEM);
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
        report_errno(MICROKERNEL_EAGAIN);
        save_image(window);
        queue_push(window);
        continue;
      }
      microkernel_process_t *child = &microkernel_processes[child_index];
      child->pid = microkernel_next_pid++;
      // A copy starts in the group and the session of its parent, which is the
      // rule a shell relies on before it calls setpgid on the child.
      child->pgid = process->pgid;
      child->session = process->session;
      child->parent_pid = process->pid;
      child->state = MICROKERNEL_STATE_RUNNABLE;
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
      child->io_mode = MICROKERNEL_IO_NONE;
      child->io_result = 0;
      // The handler table is inherited, a signal that was pending is not.
      child->signal_queue_count = 0;
      child->signal_pending = 0;
      child->signal_blocked = process->signal_blocked;
      for (int number = 0; number < MICROKERNEL_SIGNAL_SLOTS; number++) {
        child->signal_handler[number] = process->signal_handler[number];
        child->signal_handler_mask[number] =
            process->signal_handler_mask[number];
        child->signal_flags[number] = process->signal_flags[number];
      }
      child->signal_saved_blocked = 0;
      child->signal_wait_set = 0;
      child->signal_wait_number = 0;
      child->signal_wait_info = 0;
      child->signal_wait_timeout = 0;
      child->signal_wait_kind = 0;
      child->signal_wait_result = -1;
      child->wait_deadline = 0;
      child->wait_timed = 0;
      // A copy starts with no event of its own and no wait request behind it.
      child->wait_active = 0;
      child->wait_idtype = -1;
      child->wait_info = 0;
      child->wait_code = 0;
      child->wait_event_status = 0;
      child->stop_signal = 0;
      child->stop_pending = 0;
      child->continue_pending = 0;
      child->exit_signal = 0;
      child->signal_frame.magic = 0;
      child->sigreturn_pending = 0;
      // A child inherits the registered callbacks and gets its own copy, so
      // running them at its exit leaves the parent table untouched.
      child->atexit_count = process->atexit_count;
      for (int slot = 0; slot < process->atexit_count; slot++) {
        child->atexit_entries[slot] = process->atexit_entries[slot];
      }
      for (int fd = 0; fd < MICROKERNEL_FD_MAX; fd++) {
        child->fd_mode[fd] = process->fd_mode[fd];
        child->fd_pipe[fd] = process->fd_pipe[fd];
        child->fd_flags[fd] = process->fd_flags[fd];
        child->fd_cloexec[fd] = process->fd_cloexec[fd];
        child->fd_offset[fd] = process->fd_offset[fd];
        child->fd_file_size[fd] = process->fd_file_size[fd];
        if (child->fd_mode[fd] == MICROKERNEL_FD_FILE_REMOTE) {
          // The remote slot belongs to another instance and the host holds one
          // reference for the whole session, so a fork adds nothing.
          continue;
        }
        if (child->fd_mode[fd] == MICROKERNEL_FD_FILE) {
          int file_index = child->fd_pipe[fd];
          if (file_index >= 0 && file_index < MICROKERNEL_FILE_COUNT) {
            microkernel_files[file_index].open_count++;
          }
          continue;
        }
        int pipe_index = child->fd_pipe[fd];
        if (pipe_index < 0 || pipe_index >= MICROKERNEL_PIPE_COUNT) {
          continue;
        }
        if (child->fd_mode[fd] == MICROKERNEL_FD_READ) {
          microkernel_pipes[pipe_index].readers++;
        }
        if (child->fd_mode[fd] == MICROKERNEL_FD_WRITE) {
          microkernel_pipes[pipe_index].writers++;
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
  if (microkernel_queue_head >= microkernel_queue_tail) {
    microkernel_queue_head = 0;
    microkernel_queue_tail = 0;
  }
  // A run can end with every live process parked on something only the host can
  // supply. The status tells the host that, instead of letting it read the exit
  // code of a process that has not finished.
  if (microkernel_state_run_status == MICROKERNEL_RUN_DONE &&
      microkernel_processes[0].state != MICROKERNEL_STATE_EXITED) {
    for (int index = 0; index < MICROKERNEL_MAX_PROCESSES; index++) {
      if (microkernel_processes[index].state == MICROKERNEL_STATE_BLOCKED) {
        microkernel_state_run_status = MICROKERNEL_RUN_BLOCKED;
        break;
      }
    }
  }
  return microkernel_processes[0].exit_code;
}

// The host calls this after it has run the new program and knows its exit code.
// The queue and the process table are already set up, so the loop continues
// from where the exec stopped it.
int microkernel_resume(void) {
  microkernel_state_run_status = MICROKERNEL_RUN_DONE;
  microkernel_turn_budget = -1;
  return drive_turns();
}

// The host drives one turn at a time, so it can hand a signal to an instance
// that is running rather than parked on a host request. The queue, the process
// table and the images stay as they are between calls.
int microkernel_step(void) {
  microkernel_state_run_status = MICROKERNEL_RUN_DONE;
  microkernel_turn_budget = 1;
  return run_turns();
}

static int find_process(int pid) {
  for (int index = 0; index < MICROKERNEL_MAX_PROCESSES; index++) {
    if (microkernel_processes[index].state != MICROKERNEL_STATE_FREE &&
        microkernel_processes[index].pid == pid) {
      return index;
    }
  }
  return -1;
}

int microkernel_exit(int pid) {
  int index = find_process(pid);
  if (index < 0) {
    return -1;
  }
  return microkernel_processes[index].exit_code;
}

int microkernel_frames(int pid) {
  int index = find_process(pid);
  if (index < 0) {
    return -1;
  }
  microkernel_image_header_t *header =
      (microkernel_image_header_t *)microkernel_saved[microkernel_processes[index].slot];
  return (int)header->frame_count;
}

int microkernel_max_depth(int pid) {
  int index = find_process(pid);
  if (index < 0) {
    return -1;
  }
  return microkernel_processes[index].max_depth;
}

int microkernel_walk(int pid) {
  int index = find_process(pid);
  if (index < 0) {
    return -1;
  }
  load_image(index);
  microkernel_image_header_t *header = (microkernel_image_header_t *)microkernel_active;
  int count = 0;
  for (void *frame = header->frame_head; frame != 0;
       frame = forkable_frame_promise(frame)->next) {
    count++;
  }
  return count;
}
