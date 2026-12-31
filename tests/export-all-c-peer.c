#include <stdarg.h>
#include <string.h>
typedef int (*unary)(int);
typedef int (*mixed)(int, ...);
int peer_value = 31;
extern int counter, bias;
extern int public_value, public_call(void);
extern const char label[];
extern const int untouched;
extern unary const callback;
extern int *const pointer;
extern int invoke(unary, int);
extern unary lookup(void);
extern int sum(int, ...), via_pointer(mixed);
extern mixed const sum_ptr;
static int twice(int n) { return 2 * n; }
static int host_variadic(int count, ...) {
    va_list ap;
    va_start(ap, count);
    int total = 0;
    for (int i = 0; i < count; ++i) {
        total += va_arg(ap, int);
        total += (int)(va_arg(ap, double) * 2);
    }
    va_end(ap);
    return total;
}

int main(void) {
    if (counter || bias != 7 || pointer != &bias || strcmp(label, "native") || untouched != 91) return 1;
    if (public_value != 32 || public_call() != 42) return 6;
    counter = 1;
    if (invoke(twice, 5) != 42 || counter != 2 || lookup() != callback || callback(39) != 42) return 2;
    if (sum_ptr != sum || via_pointer(sum) != 19) return 3;
    if (via_pointer(host_variadic) != 22) return 7;
    // Exhaust both register banks and read the rest in stack order.
    if (sum_ptr(9, 1, 1.5, 2, 2.5, 3, 3.5, 4, 4.5, 5, 5.5, 6, 6.5, 7, 7.5, 8, 8.5, 9, 9.5) != 91) return 4;
#if defined(__ELF__)
    extern int other_bias, other_sum(int, ...);
    other_bias = 13;
    if (*pointer != 13 || other_sum(1, 2, 3.5) != 7) return 5;
#endif
    return 0;
}
