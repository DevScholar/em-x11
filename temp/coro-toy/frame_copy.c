// Fork preview at the IR level. The suspendable function is prepared by the
// plugin pass, then two copies of its frame are resumed independently. The
// clone is a byte copy of linear memory, so this shows that a parked
// continuation is self contained data in this toy.
typedef void (*ResumeFunction)(void *);

extern void *toy_leaf_coro(int seed) __asm__("toy_leaf.coro");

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

  // The spilled local sits at offset 28 in the frame this pass builds, after
  // the resume slot, the destroy slot, the 16 byte promise and the index. The
  // layout is implementation defined, so this offset is specific to the toy.
  *(int *)(clone + 28) = 100;
  ResumeFunction clone_resume = *(ResumeFunction *)clone;
  clone_resume(clone);
  int clone_result = *(int *)(clone + 12);

  return parent_result * 1000 + clone_result;
}
