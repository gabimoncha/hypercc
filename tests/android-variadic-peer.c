#include <setjmp.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

extern void *get(int);
extern int self(void), host_print(void *, char *);
extern double host_real(void *), nine(void *);
extern long aggregate(void *, int);
extern int pointer_reads(void);

static double real(int n, ...) {
    double t = 0;
    va_list ap;
    va_start(ap, n);
    for (int i = 0; i < n; i++) t = t * 3 + va_arg(ap, double);
    va_end(ap);
    return t;
}
static int entered;
static long foreign(int n, ...) { return ++entered + n; }
#define A(i) ((i) * 1000000007L)
#define ALL A(1), A(2), A(3), A(4), A(5), A(6), A(7), A(8), A(9), A(10), A(11), A(12)
static long fold(long t, int n) {
    for (int i = 1; i <= n; i++) t = t * 7 + A(i);
    return t;
}
static sigjmp_buf trap;
static void trapped(int s) { siglongjmp(trap, s); }

int main(void) {
    int status = self();
    if (status) return status;
    // Cover each split between registers and the stack.
    for (int n = 0; n <= 12; n++) {
        if (((long (*)(int, ...))get(0))(n, ALL) != fold(0, n)) return 11;
        if (((long (*)(long, int, ...))get(1))(5, n, ALL) != fold(5, n)) return 12;
        if (((long (*)(long, double, long, int, ...))get(2))(5, 2.0, 7, n, ALL) != fold(21, n)) return 13;
        if (((long (*)(long, long, long, int, ...))get(3))(1, 2, 3, n, ALL) != fold(14, n)) return 14;
        if (((long (*)(long, long, long, long, int, ...))get(4))(1, 2, 3, 4, n, ALL) != fold(30, n)) return 15;
    }
    if (((int (*)(int, ...))get(5))(0, "A", 2, 3u) != 70) return 16;
    char out[100];
    host_print((void *)snprintf, out);
    if (strcmp(out, "-7 text 3.25 1099511627776 0.5 1 2 3 4000000000")) return 17;
    if (host_real((void *)real) != 24.5) return 18;
    // The entry cannot recover these types, so it must not return a value.
    signal(SIGILL, trapped);
    signal(SIGTRAP, trapped);
    for (volatile int i = 6; i <= 7; i++)
        if (!sigsetjmp(trap, 1)) {
            ((double (*)(int, ...))get(i))(2, 1.0, 2.0);
            return 19;
        }
    struct { int a, b; } pair = {3, 4};
    struct { long a, b, c; } big = {5, 6, 7};
    for (volatile int i = 8; i <= 11; i++)
        if (!sigsetjmp(trap, 1)) {
            long (*entry)(int, ...) = (long (*)(int, ...))get(i);
            if (i == 8) entry(1, (__int128)2 << 64 | 3, 4);
            else if (i == 9) entry(1, pair, 5);
            else if (i == 10) entry(1, big, 8);
            else entry(1, 2.5, 9);
            return 20 + i;
        }
    // The module cannot make these calls natively. Its own targets still work.
    if (nine(get(6)) != 9841 || pointer_reads() != 1) return 40;
    if (aggregate(get(8), 0) != 234 || aggregate(get(9), 1) != 45 || aggregate(get(10), 2) != 78) return 41;
    for (volatile int i = 0; i <= 3; i++)
        if (!sigsetjmp(trap, 1)) {
            if (i == 3) nine((void *)real);
            else aggregate((void *)foreign, i);
            return 50 + i;
        }
    if (entered || pointer_reads() != 2) return 60;
    return 0;
}
