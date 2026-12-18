static unsigned char hwjs_heap[65536];
static unsigned int hwjs_offset;

void *hwjs_alloc(int size) {
  void *block = &hwjs_heap[hwjs_offset];
  hwjs_offset += (unsigned int)(size + 7) & ~7u;
  return block;
}

// Programs without the fork kernel still register their frames. The calls are
// noise here, so the placeholder does nothing.
void hwjs_register_frame(void *frame) { (void)frame; }
