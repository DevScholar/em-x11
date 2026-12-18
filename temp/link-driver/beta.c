extern int child_value(void);

int entry(void) { return child_value() + 1; }
