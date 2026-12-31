#include "variadic.h"
#include <cstdio>
double Sum::operator()(int n) const { return add(n, 1.5f, 2L, 'c', short(-4), "text", this); }
Big many(int a) { return pick(Big{{1, 2, 3}}, a, 2, 3, 4, 5, 6, 7, 8, 9.5, 10, 11ul); }
std::string show(double x, const char* s) {
    char buf[64];
    int n = std::snprintf(buf, sizeof buf, "%s|%.2f|%d|%lld|%c|%%", s, x, -7, 1ll << 40, 'z');
    return std::string(buf, std::size_t(n));
}
int none() { return add2(5); }
