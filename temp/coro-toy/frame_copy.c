// Fork preview at the IR level. The suspendable function is prepared by the
// plugin pass, then two copies of its frame are resumed independently. The
// clone is a byte copy of linear memory, so this shows that a parked
// continuation is self contained data in this toy.
typedef void (*ResumeFunction)(void *);

extern void *toy_leaf_coro(int seed) __asm__("toy_leaf.coro");

// The frame layout is implementation defined and moved between LLVM versions,
// so the probe looks for the spilled local instead of naming its offset. While
// the frame is parked, that word holds the value the function computed before
// the suspend, which is the seed plus one.
int frame_copy_spill_offset;

int read_frame_copy_spill_offset(void) { return frame_copy_spill_offset; }

int run_frame_copy(int seed) {
  void *parent = toy_leaf_coro(seed);

  unsigned char clone[48];
  for (int index = 0; index < 32; index++) {
    clone[index] = ((const unsigned char *)parent)[index];
  }

  // Slot 0 of the frame holds the resume entry, the same layout the wasm
  // backend uses for clang coroutines.
  ResumeFunction parent_resume = *(ResumeFunction *)parent;
  parent_resume(parent);
  // The promise sits at offset 8, done at offset 8 and result at offset 12.
  int parent_result = *(int *)((unsigned char *)parent + 12);

  frame_copy_spill_offset = -1;
  for (int offset = 16; offset <= 40; offset += 4) {
    if (*(int *)((const unsigned char *)parent + offset) == seed + 1) {
      frame_copy_spill_offset = offset;
      break;
    }
  }
  if (frame_copy_spill_offset < 0) {
    return -1;
  }
  *(int *)(clone + frame_copy_spill_offset) = 100;
  ResumeFunction clone_resume = *(ResumeFunction *)clone;
  clone_resume(clone);
  int clone_result = *(int *)(clone + 12);

  return parent_result * 1000 + clone_result;
}
