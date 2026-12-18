// Two process kernel for the fork demo. The active image is the address space
// of the running process. Every saved image is a byte copy at the same base,
// so no pointer inside a frame needs relocation for the switch.
#define HWJS_IMAGE_SIZE 65536
#define HWJS_MAX_PROCESSES 8
#define HWJS_HEADER_SIZE 16
#define HWJS_QUEUE_SIZE 64
#define HWJS_MAX_DEPTH 16
#define HWJS_PRIVATE_MAX 2048
#define HWJS_STATIC_MAX 8192
#define HWJS_ARENA_MAX 16384
#define HWJS_MAX_GAPS 4
#define HWJS_STATE_FREE 0
#define HWJS_STATE_RUNNABLE 1
#define HWJS_STATE_EXITED 2

// Globals in this section stay shared by every process. Everything else that
// is mutable is listed in hwjs_private_regions and copied with the image.
#define HWJS_SHARED __attribute__((section("hwjs_shared")))

typedef struct {
  int done;
  int result;
  void *child;
  void *next;
} hwjs_promise_t;

typedef struct {
  void *address;
  unsigned int size;
} hwjs_private_region_t;

typedef struct {
  unsigned char *start;
  unsigned char *end;
} hwjs_gap_t;

typedef struct {
  unsigned int frame_count;
  void *frame_head;
  unsigned int reserved[2];
} hwjs_image_header_t;

typedef struct {
  int pid;
  int parent_pid;
  int fork_result;
  int state;
  int exit_code;
  int slot;
  int depth;
  int max_depth;
  void *stack[HWJS_MAX_DEPTH];
} hwjs_process_t;

extern hwjs_promise_t *hwjs_frame_promise(void *frame);
extern void hwjs_frame_resume(void *frame);
extern int hwjs_frame_done(void *frame);
extern int hwjs_frame_result(void *frame);
extern void *hwjs_frame_child(void *frame);
extern hwjs_private_region_t *hwjs_private_regions;
extern unsigned int hwjs_private_region_count;
extern hwjs_private_region_t *hwjs_shared_regions;
extern unsigned int hwjs_shared_region_count;

// Both symbols come from the linker and only exist when libc is in the module.
// A weak undefined data symbol resolves to zero, so the kernel can ask for the
// libc path and fall back to the descriptor table when it is not there.
extern unsigned char __heap_base __attribute__((weak));
extern void *sbrk(int increment) __attribute__((weak));

static unsigned char hwjs_active[HWJS_IMAGE_SIZE] HWJS_SHARED;
static unsigned char hwjs_saved[HWJS_MAX_PROCESSES][HWJS_IMAGE_SIZE] HWJS_SHARED;
static unsigned char hwjs_private_saved[HWJS_MAX_PROCESSES][HWJS_PRIVATE_MAX]
    HWJS_SHARED;
static unsigned int hwjs_private_saved_size[HWJS_MAX_PROCESSES] HWJS_SHARED;
static unsigned char hwjs_static_saved[HWJS_MAX_PROCESSES][HWJS_STATIC_MAX]
    HWJS_SHARED;
static unsigned int hwjs_static_saved_size[HWJS_MAX_PROCESSES] HWJS_SHARED;
static unsigned char hwjs_arena_saved[HWJS_MAX_PROCESSES][HWJS_ARENA_MAX]
    HWJS_SHARED;
static unsigned int hwjs_arena_saved_size[HWJS_MAX_PROCESSES] HWJS_SHARED;
static hwjs_gap_t hwjs_gaps[HWJS_MAX_GAPS] HWJS_SHARED;
static int hwjs_gap_count HWJS_SHARED;
static int hwjs_libc_mode HWJS_SHARED;
static unsigned int hwjs_static_bytes HWJS_SHARED;
static unsigned int hwjs_arena_bytes HWJS_SHARED;
static int hwjs_debug_libc_overflow HWJS_SHARED;
static unsigned int hwjs_saved_size[HWJS_MAX_PROCESSES] HWJS_SHARED;
static hwjs_process_t hwjs_processes[HWJS_MAX_PROCESSES] HWJS_SHARED;
static unsigned int hwjs_active_offset HWJS_SHARED = HWJS_HEADER_SIZE;
static int hwjs_current HWJS_SHARED;
static int hwjs_next_pid HWJS_SHARED = 2;
static int hwjs_fork_pending HWJS_SHARED;
static int hwjs_debug_requests HWJS_SHARED;
static int hwjs_debug_pending HWJS_SHARED;
static int hwjs_debug_private_overflow HWJS_SHARED;
static int hwjs_debug_depth_overflow HWJS_SHARED;
static unsigned int hwjs_private_total HWJS_SHARED;
static int hwjs_queue[HWJS_QUEUE_SIZE] HWJS_SHARED;
static int hwjs_queue_head HWJS_SHARED;
static int hwjs_queue_tail HWJS_SHARED;

void *hwjs_alloc(int size) {
  unsigned int aligned = ((unsigned int)size + 7u) & ~7u;
  void *block = hwjs_active + hwjs_active_offset;
  hwjs_active_offset += aligned;
  return block;
}

void hwjs_register_frame(void *frame) {
  hwjs_image_header_t *header = (hwjs_image_header_t *)hwjs_active;
  hwjs_promise_t *promise = hwjs_frame_promise(frame);
  promise->next = header->frame_head;
  header->frame_head = frame;
  header->frame_count++;
}

void hwjs_kernel_request_fork(void) {
  hwjs_fork_pending = 1;
  hwjs_debug_requests++;
}

int hwjs_kernel_debug_requests(void) { return hwjs_debug_requests; }

int hwjs_kernel_debug_pending(void) { return hwjs_debug_pending; }

int hwjs_kernel_debug_overflow(void) { return hwjs_debug_private_overflow; }

int hwjs_kernel_debug_depth(void) { return hwjs_debug_depth_overflow; }

int hwjs_kernel_private_size(void) { return (int)hwjs_private_total; }

int hwjs_kernel_private_regions(void) { return (int)hwjs_private_region_count; }

int hwjs_kernel_libc_mode(void) { return hwjs_libc_mode; }

int hwjs_kernel_static_bytes(void) { return (int)hwjs_static_bytes; }

int hwjs_kernel_arena_bytes(void) { return (int)hwjs_arena_bytes; }

int hwjs_kernel_libc_overflow(void) { return hwjs_debug_libc_overflow; }

int hwjs_kernel_fork_result(void) {
  return hwjs_processes[hwjs_current].fork_result;
}

int hwjs_getpid(void) { return hwjs_processes[hwjs_current].pid; }

static void save_private(int slot) {
  unsigned int offset = 0;
  for (unsigned int index = 0; index < hwjs_private_region_count; index++) {
    hwjs_private_region_t *region = &hwjs_private_regions[index];
    if (offset + region->size > HWJS_PRIVATE_MAX) {
      hwjs_debug_private_overflow = 1;
      break;
    }
    unsigned char *source = (unsigned char *)region->address;
    for (unsigned int byte = 0; byte < region->size; byte++) {
      hwjs_private_saved[slot][offset + byte] = source[byte];
    }
    offset += region->size;
  }
  hwjs_private_saved_size[slot] = offset;
}

static void load_private(int slot) {
  unsigned int offset = 0;
  for (unsigned int index = 0; index < hwjs_private_region_count; index++) {
    hwjs_private_region_t *region = &hwjs_private_regions[index];
    if (offset + region->size > HWJS_PRIVATE_MAX) {
      hwjs_debug_private_overflow = 1;
      break;
    }
    unsigned char *target = (unsigned char *)region->address;
    for (unsigned int byte = 0; byte < region->size; byte++) {
      target[byte] = hwjs_private_saved[slot][offset + byte];
    }
    offset += region->size;
  }
}

static void add_gap(unsigned char *start, unsigned char *end) {
  if (start >= end || hwjs_gap_count >= HWJS_MAX_GAPS) {
    return;
  }
  hwjs_gaps[hwjs_gap_count].start = start;
  hwjs_gaps[hwjs_gap_count].end = end;
  hwjs_gap_count++;
  hwjs_static_bytes += (unsigned int)(end - start);
}

// The static data of the program and of libc lies between the lowest mutable
// program global and the heap base. The kernel state is inside that span and
// has to stay shared, so the copy covers the span minus the shared section.
// Without libc the heap base is zero and the kernel keeps the descriptor path.
static void build_static_gaps(void) {
  hwjs_gap_count = 0;
  hwjs_static_bytes = 0;
  hwjs_libc_mode = 0;
  unsigned char *heapBase = (unsigned char *)&__heap_base;
  if (heapBase == 0 || sbrk == 0 || hwjs_private_region_count == 0) {
    return;
  }

  unsigned char *lowest = heapBase;
  for (unsigned int index = 0; index < hwjs_private_region_count; index++) {
    unsigned char *address = (unsigned char *)hwjs_private_regions[index].address;
    if (address < lowest) {
      lowest = address;
    }
  }

  unsigned char *sharedStart = 0;
  unsigned char *sharedEnd = 0;
  for (unsigned int index = 0; index < hwjs_shared_region_count; index++) {
    unsigned char *address = (unsigned char *)hwjs_shared_regions[index].address;
    unsigned char *limit = address + hwjs_shared_regions[index].size;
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

  if (hwjs_static_bytes > HWJS_STATIC_MAX) {
    hwjs_debug_libc_overflow = 1;
    hwjs_gap_count = 0;
    hwjs_static_bytes = 0;
    return;
  }
  hwjs_libc_mode = 1;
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
  if (!hwjs_libc_mode) {
    return;
  }
  unsigned int offset = 0;
  for (int index = 0; index < hwjs_gap_count; index++) {
    unsigned char *cursor = hwjs_gaps[index].start;
    while (cursor < hwjs_gaps[index].end) {
      hwjs_static_saved[slot][offset++] = *cursor++;
    }
  }
  hwjs_static_saved_size[slot] = offset;

  unsigned int size = arena_size();
  if (size > HWJS_ARENA_MAX) {
    hwjs_debug_libc_overflow = 1;
    size = HWJS_ARENA_MAX;
  }
  unsigned char *heapBase = (unsigned char *)&__heap_base;
  for (unsigned int byte = 0; byte < size; byte++) {
    hwjs_arena_saved[slot][byte] = heapBase[byte];
  }
  hwjs_arena_saved_size[slot] = size;
  if (size > hwjs_arena_bytes) {
    hwjs_arena_bytes = size;
  }
}

static void load_libc_state(int slot) {
  if (!hwjs_libc_mode) {
    return;
  }
  unsigned int offset = 0;
  for (int index = 0; index < hwjs_gap_count; index++) {
    unsigned char *cursor = hwjs_gaps[index].start;
    while (cursor < hwjs_gaps[index].end) {
      *cursor++ = hwjs_static_saved[slot][offset++];
    }
  }

  unsigned int size = hwjs_arena_saved_size[slot];
  unsigned char *heapBase = (unsigned char *)&__heap_base;
  for (unsigned int byte = 0; byte < size; byte++) {
    heapBase[byte] = hwjs_arena_saved[slot][byte];
  }
}

static void save_image(int index) {
  int slot = hwjs_processes[index].slot;
  unsigned int size = hwjs_active_offset;
  hwjs_saved_size[slot] = size;
  for (unsigned int byte = 0; byte < size; byte++) {
    hwjs_saved[slot][byte] = hwjs_active[byte];
  }
  save_private(slot);
  save_libc_state(slot);
}

static void load_image(int index) {
  int slot = hwjs_processes[index].slot;
  unsigned int size = hwjs_saved_size[slot];
  for (unsigned int byte = 0; byte < size; byte++) {
    hwjs_active[byte] = hwjs_saved[slot][byte];
  }
  hwjs_active_offset = size;
  load_private(slot);
  load_libc_state(slot);
}

static void queue_push(int index) {
  if (hwjs_queue_tail < HWJS_QUEUE_SIZE) {
    hwjs_queue[hwjs_queue_tail++] = index;
  }
}

static int queue_pop(void) {
  if (hwjs_queue_head >= hwjs_queue_tail) {
    return -1;
  }
  return hwjs_queue[hwjs_queue_head++];
}

static int allocate_process_slot(void) {
  for (int index = 0; index < HWJS_MAX_PROCESSES; index++) {
    if (hwjs_processes[index].state == HWJS_STATE_FREE) {
      return index;
    }
  }
  return -1;
}

static void copy_saved_image(int from_slot, int to_slot) {
  unsigned int size = hwjs_saved_size[from_slot];
  for (unsigned int byte = 0; byte < size; byte++) {
    hwjs_saved[to_slot][byte] = hwjs_saved[from_slot][byte];
  }
  hwjs_saved_size[to_slot] = size;
  unsigned int private_size = hwjs_private_saved_size[from_slot];
  for (unsigned int byte = 0; byte < private_size; byte++) {
    hwjs_private_saved[to_slot][byte] = hwjs_private_saved[from_slot][byte];
  }
  hwjs_private_saved_size[to_slot] = private_size;
  unsigned int static_size = hwjs_static_saved_size[from_slot];
  for (unsigned int byte = 0; byte < static_size; byte++) {
    hwjs_static_saved[to_slot][byte] = hwjs_static_saved[from_slot][byte];
  }
  hwjs_static_saved_size[to_slot] = static_size;
  unsigned int arena_size = hwjs_arena_saved_size[from_slot];
  for (unsigned int byte = 0; byte < arena_size; byte++) {
    hwjs_arena_saved[to_slot][byte] = hwjs_arena_saved[from_slot][byte];
  }
  hwjs_arena_saved_size[to_slot] = arena_size;
}

int hwjs_kernel_run(void *root) {
  for (int index = 0; index < HWJS_MAX_PROCESSES; index++) {
    hwjs_processes[index].state = HWJS_STATE_FREE;
    hwjs_processes[index].slot = index;
    hwjs_processes[index].exit_code = 0;
  }
  hwjs_queue_head = 0;
  hwjs_queue_tail = 0;
  hwjs_next_pid = 2;
  hwjs_current = 0;
  hwjs_private_total = 0;
  for (unsigned int index = 0; index < hwjs_private_region_count; index++) {
    hwjs_private_total += hwjs_private_regions[index].size;
  }
  if (hwjs_private_total > HWJS_PRIVATE_MAX) {
    hwjs_debug_private_overflow = 1;
  }
  build_static_gaps();

  hwjs_processes[0].pid = 1;
  hwjs_processes[0].parent_pid = 0;
  hwjs_processes[0].state = HWJS_STATE_RUNNABLE;
  hwjs_processes[0].depth = 1;
  hwjs_processes[0].max_depth = 1;
  hwjs_processes[0].stack[0] = root;

  // The root ramp already ran to its first suspend, so a child frame may be
  // waiting. It goes on top of the parent and runs first.
  void *firstChild = hwjs_frame_child(root);
  if (firstChild != 0 && hwjs_processes[0].depth < HWJS_MAX_DEPTH) {
    hwjs_processes[0].stack[hwjs_processes[0].depth++] = firstChild;
    hwjs_processes[0].max_depth = hwjs_processes[0].depth;
  }

  save_image(0);
  queue_push(0);

  int window = -1;
  while ((window = queue_pop()) >= 0) {
    hwjs_process_t *process = &hwjs_processes[window];
    if (process->state != HWJS_STATE_RUNNABLE) {
      continue;
    }
    hwjs_current = window;
    load_image(window);

    // One turn resumes one frame, the top of the shadow stack. Nothing below
    // it runs, so the tree never lives on the wasm call stack. A fork can be
    // pending before the first turn when the ramp itself reached the fork
    // suspend, and then the frame must not be resumed before the copy.
    void *frame = process->stack[process->depth - 1];
    if (!hwjs_fork_pending && !hwjs_frame_done(frame)) {
      hwjs_frame_resume(frame);
    }
    save_image(window);

    if (hwjs_frame_done(frame)) {
      process->depth--;
      if (process->depth == 0) {
        process->exit_code = hwjs_frame_result(frame);
        process->state = HWJS_STATE_EXITED;
        continue;
      }
      queue_push(window);
      continue;
    }

    void *nextFrame = hwjs_frame_child(frame);
    if (nextFrame != 0) {
      if (process->depth >= HWJS_MAX_DEPTH) {
        hwjs_debug_depth_overflow = 1;
        process->exit_code = -1;
        process->state = HWJS_STATE_EXITED;
        continue;
      }
      process->stack[process->depth++] = nextFrame;
      if (process->depth > process->max_depth) {
        process->max_depth = process->depth;
      }
      queue_push(window);
      continue;
    }

    if (hwjs_fork_pending) {
      hwjs_fork_pending = 0;
      hwjs_debug_pending++;
      int child_index = allocate_process_slot();
      if (child_index < 0) {
        continue;
      }
      hwjs_process_t *child = &hwjs_processes[child_index];
      child->pid = hwjs_next_pid++;
      child->parent_pid = process->pid;
      child->state = HWJS_STATE_RUNNABLE;
      child->slot = child_index;
      child->fork_result = 0;
      child->exit_code = 0;
      child->depth = process->depth;
      child->max_depth = process->max_depth;
      for (int level = 0; level < process->depth; level++) {
        child->stack[level] = process->stack[level];
      }
      copy_saved_image(process->slot, child->slot);
      process->fork_result = child->pid;
      queue_push(child_index);
      queue_push(window);
    } else {
      queue_push(window);
    }
  }
  return hwjs_processes[0].exit_code;
}

static int find_process(int pid) {
  for (int index = 0; index < HWJS_MAX_PROCESSES; index++) {
    if (hwjs_processes[index].state != HWJS_STATE_FREE &&
        hwjs_processes[index].pid == pid) {
      return index;
    }
  }
  return -1;
}

int hwjs_kernel_exit(int pid) {
  int index = find_process(pid);
  if (index < 0) {
    return -1;
  }
  return hwjs_processes[index].exit_code;
}

int hwjs_kernel_frames(int pid) {
  int index = find_process(pid);
  if (index < 0) {
    return -1;
  }
  hwjs_image_header_t *header =
      (hwjs_image_header_t *)hwjs_saved[hwjs_processes[index].slot];
  return (int)header->frame_count;
}

int hwjs_kernel_max_depth(int pid) {
  int index = find_process(pid);
  if (index < 0) {
    return -1;
  }
  return hwjs_processes[index].max_depth;
}

int hwjs_kernel_walk(int pid) {
  int index = find_process(pid);
  if (index < 0) {
    return -1;
  }
  load_image(index);
  hwjs_image_header_t *header = (hwjs_image_header_t *)hwjs_active;
  int count = 0;
  for (void *frame = header->frame_head; frame != 0;
       frame = hwjs_frame_promise(frame)->next) {
    count++;
  }
  return count;
}
