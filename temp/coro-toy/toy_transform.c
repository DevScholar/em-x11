extern void forkable_suspend(void);

int toy_leaf(int seed) {
  int first = seed + 1;
  forkable_suspend();
  int second = first * 2;
  return second + first;
}

int toy_entry(int seed) { return toy_leaf(seed); }
