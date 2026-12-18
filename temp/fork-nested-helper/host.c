#include <stdio.h>
extern int em_x11_nested_start(void);
int main(void) { printf("nested parent %d\n", em_x11_nested_start()); return 0; }
