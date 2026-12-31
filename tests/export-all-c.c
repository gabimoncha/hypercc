// Link this object with a separately compiled Clang caller.
#include <stdarg.h>
typedef int (*unary)(int);
typedef int (*mixed)(int, ...);
extern int peer_value;
static int hidden = 3;
static int add(int n) { return n + hidden; }
inline int inline_only(int n) { return n; }
int counter;
int bias = 7;
const char label[] = "native";
const int untouched = 91;
unary const callback = add;
int *const pointer = &bias;
#ifdef __APPLE__
extern int labeled __asm__("_public_value");
int public_function(void) __asm__("_public_call");
#else
extern int labeled __asm__("public_value");
int public_function(void) __asm__("public_call");
#endif
int labeled = 32;
int public_function(void) { return labeled + 10; }
int invoke(unary fn, int n) { return fn(n) + peer_value + counter++; }
unary lookup(void) { return add; }

int sum(int n, ...) {
    va_list ap, copy;
    va_start(ap, n);
    va_copy(copy, ap);
    int total = va_arg(copy, int);
    va_end(copy);
    for (int i = 0; i < n; ++i) {
        total += va_arg(ap, int);
        total += (int)va_arg(ap, double);
    }
    va_end(ap);
    return total;
}
mixed const sum_ptr = sum;
int via_pointer(mixed fn) { return fn(2, 4, 3.5, 6, 2.5); }

#if defined(__ELF__)
extern int other_bias __attribute__((alias("bias")));
extern int other_sum(int, ...) __attribute__((alias("sum")));
#endif
