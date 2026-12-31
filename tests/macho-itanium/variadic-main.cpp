#include "variadic.h"
#include <cstdarg>
#include <cstdio>
#include <cstring>
double add(int n, ...) {
    va_list a;
    va_start(a, n);
    double r = n + va_arg(a, double);
    r += double(va_arg(a, long));
    r += va_arg(a, int);
    r += va_arg(a, int);
    r += double(std::strlen(va_arg(a, const char*)));
    r += va_arg(a, void*) != nullptr;
    va_end(a);
    return r;
}
int add2(int n, ...) { return n * 2; }
Big pick(Big b, int a, int c, int d, int e, int f, int g, int h, int i, ...) {
    va_list v;
    va_start(v, i);
    double x = va_arg(v, double);
    int y = va_arg(v, int);
    unsigned long z = va_arg(v, unsigned long);
    va_end(v);
    return {{b.v[2] + a + c + d + e + f + g + h + i, long(x * 2), long(y + z)}};
}
int main() {
    Big b = many(100);
    if (Sum{}(10) != 10 + 1.5 + 2 + 99 - 4 + 4 + 1 || none() != 10) return 1;
    if (b.v[0] != 3 + 100 + 2 + 3 + 4 + 5 + 6 + 7 + 8 || b.v[1] != 19 || b.v[2] != 21) return 2;
    return show(3.14159, "pi") != "pi|3.14|-7|1099511627776|z|%";
}
