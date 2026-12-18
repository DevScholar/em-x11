extern void forkable_suspend(void);
extern int toy_leaf(int seed);

// Two markers in one straight line block, which the earlier pass version could
// not handle.
int two_points(int seed) {
  int first = seed + 1;
  forkable_suspend();
  int second = first * 2;
  forkable_suspend();
  return second + first;
}

// Marker inside a loop. The suspend point sits in a block with a phi and a
// back edge.
int in_loop(int count) {
  int total = 0;
  for (int index = 0; index < count; index++) {
    if (index == 2) {
      forkable_suspend();
    }
    total += index;
  }
  return total;
}

// Three returns, only one of which suspends.
int branchy(int value) {
  if (value > 10) {
    forkable_suspend();
    return value + 1;
  }
  if (value > 5) {
    return value + 2;
  }
  return value + 3;
}

// No marker in this function. Suspension reaches it from toy_leaf, so the pass
// has to turn it into a coroutine and drive the child frame.
int chain(int seed) { return toy_leaf(seed) + 1; }

int run_shapes(int count) {
  return two_points(3) + in_loop(count) + branchy(12) + branchy(7) +
         branchy(1) + chain(20);
}
