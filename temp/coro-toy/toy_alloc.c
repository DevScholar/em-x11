static unsigned char forkable_heap[65536];
static unsigned int forkable_offset;

void *forkable_alloc(int size) {
  void *block = &forkable_heap[forkable_offset];
  forkable_offset += (unsigned int)(size + 7) & ~7u;
  return block;
}

// Programs without the fork kernel still register their frames. The calls are
// noise here, so the placeholder does nothing.
void forkable_register_frame(void *frame) { (void)frame; }
