static unsigned char microkernel_heap[65536];
static unsigned int microkernel_offset;

void *microkernel_alloc(int size) {
  void *block = &microkernel_heap[microkernel_offset];
  microkernel_offset += (unsigned int)(size + 7) & ~7u;
  return block;
}

// Programs without the fork kernel still register their frames. The calls are
// noise here, so the placeholder does nothing.
void microkernel_register_frame(void *frame) { (void)frame; }
