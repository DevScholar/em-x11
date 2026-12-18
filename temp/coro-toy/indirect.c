typedef int (*Operation)(int);

extern void forkable_suspend(void);

static int table_leaf(int value) {
  int doubled = value * 2;
  forkable_suspend();
  return doubled + 1;
}

static int table_plain(int value) { return value + 5; }

// The table hides the marker from a syntactic scan. The address taken set plus
// the call type is the conservative call graph this pass uses.
static Operation operations[2] = {table_leaf, table_plain};

int indirect_entry(int value, int which) { return operations[which](value); }

// Direct call, used to compare the trampoline path with the bounded indirect
// path in the same module.
int indirect_direct(int value) { return table_leaf(value); }
