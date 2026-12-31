#include "passing.h"
#include <cstdio>
int main() {
    int n = calls();
    if (n) std::fprintf(stderr, "passing: case %d\n", n);
    return n;
}
