// Erased addresses of private variadics, called by this module and natively.
#include <stdarg.h>
typedef void (*Slot)(void);
#define FOLD(total, n) do { \
    long t = total; va_list ap; va_start(ap, n); \
    for (int i = 0; i < n; i++) t = t * 7 + va_arg(ap, long); \
    va_end(ap); return t; } while (0)
static long v1(int n, ...) { FOLD(0, n); }
static long v2(long a, int n, ...) { FOLD(a, n); }
static long v3(long a, double x, long b, int n, ...) { FOLD(a + b * 2 + (long)x, n); }
static long v4(long a, long b, long c, int n, ...) { FOLD(a + b * 2 + c * 3, n); }
static long v5(long a, long b, long c, long d, int n, ...) { FOLD(a + b * 2 + c * 3 + d * 4, n); }
static double real(int n, ...) {
    double t = 0;
    va_list ap;
    va_start(ap, n);
    for (int i = 0; i < n; i++) t = t * 3 + va_arg(ap, double);
    va_end(ap);
    return t;
}
static long list(int n, va_list ap) {
    long t = 0;
    for (int i = 0; i < n; i++) t = t * 7 + va_arg(ap, int);
    return t;
}
static long pass(int n, ...) {
    va_list ap;
    va_start(ap, n);
    long t = list(n, ap);
    va_end(ap);
    return t;
}
static int mixed(int n, ...) {
    va_list ap;
    va_start(ap, n);
    const char *s = va_arg(ap, const char *);
    int t = n + s[0] + va_arg(ap, int) + (int)va_arg(ap, unsigned);
    va_end(ap);
    return t;
}
// Native callers place these arguments differently from a list of words, or
// in registers the entry does not save. A discarded value leaves no load.
struct Pair { int a, b; };
struct Large { long a, b, c; };
static long wide(int n, ...) {
    va_list ap;
    va_start(ap, n);
    __int128 v = va_arg(ap, __int128);
    long t = (long)(v >> 64) * 100 + (long)v * 10 + va_arg(ap, int);
    va_end(ap);
    return t;
}
static long field(int n, ...) {
    va_list ap;
    va_start(ap, n);
    long t = va_arg(ap, struct Pair).b * 10L + va_arg(ap, int);
    va_end(ap);
    return t;
}
static long large(int n, ...) {
    va_list ap;
    va_start(ap, n);
    long t = va_arg(ap, struct Large).c * 10L + va_arg(ap, int);
    va_end(ap);
    return t;
}
static long skipped(int n, ...) {
    va_list ap;
    va_start(ap, n);
    (void)va_arg(ap, double);
    long t = va_arg(ap, int);
    va_end(ap);
    return t;
}
static Slot slots[] = {(Slot)v1, (Slot)v2, (Slot)v3, (Slot)v4, (Slot)v5, (Slot)mixed, (Slot)real, (Slot)pass,
                       (Slot)wide, (Slot)field, (Slot)large, (Slot)skipped};
void *get(int i) { return (void *)slots[i]; }
// Calls inside the module keep every type.
int self(void) {
    long (*integers)(int, ...) = (long (*)(int, ...))slots[0];
    double (*reals)(int, ...) = (double (*)(int, ...))slots[6];
    if (integers(9, 1L, 2L, 3L, 4L, 5L, 6L, 7L, 8L, 9L) != v1(9, 1L, 2L, 3L, 4L, 5L, 6L, 7L, 8L, 9L)) return 1;
    if (reals(3, 1.5, 2.5, 3.5) != 24.5) return 2;
    if (reals(10, 1., 1., 1., 1., 1., 1., 1., 1., 1., 1.) != 29524) return 3;
    if (((long (*)(int, ...))slots[7])(3, 1, 2, 3) != 66) return 4;
    struct Pair pair = {3, 4};
    struct Large big = {5, 6, 7};
    if (((long (*)(int, ...))slots[8])(1, (__int128)2 << 64 | 3, 4) != 234) return 6;
    if (((long (*)(int, ...))slots[9])(1, pair, 5) != 45) return 7;
    if (((long (*)(int, ...))slots[10])(1, big, 8) != 78) return 8;
    if (((long (*)(int, ...))slots[11])(1, 2.5, 9) != 9) return 9;
    return ((int (*)(int, ...))slots[5])(0, "A", 2, 3u) != 70 ? 5 : 0;
}
// Calls that native variadic registers cannot express here. The module's own
// functions take them and any other target must trap.
int evaluated;
static void *once(void *f) { ++evaluated; return f; }
int pointer_reads(void) { return evaluated; }
double nine(void *f) {
    return ((double (*)(int, ...))once(f))(9, 1., 1., 1., 1., 1., 1., 1., 1., 1.);
}
long aggregate(void *f, int kind) {
    long (*call)(int, ...) = (long (*)(int, ...))f;
    struct Pair pair = {3, 4};
    struct Large big = {5, 6, 7};
    if (kind == 0) return call(1, (__int128)2 << 64 | 3, 4);
    if (kind == 1) return call(1, pair, 5);
    return call(1, big, 8);
}
int host_print(void *f, char *out) {
    return ((int (*)(char *, unsigned long, const char *, ...))f)(
        out, 100, "%d %s %.2f %ld %.1f %d %d %d %u", -7, "text", 3.25, 1L << 40, 0.5, 1, 2, 3, 4000000000u);
}
double host_real(void *f) { return ((double (*)(int, ...))f)(3, 1.5, 2.5, 3.5); }
