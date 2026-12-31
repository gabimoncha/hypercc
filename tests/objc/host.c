#include <stdio.h>
int run(void); int main(void) { int f = run(); printf("%d failures\n", f); return f != 0; }
