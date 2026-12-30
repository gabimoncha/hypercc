#if !defined(__ANDROID__) || !defined(__PIC__) || defined(__PIE__)
#error incorrect Android predefines
#endif

// Use a C alias so this tests a dynamic import, not a builtin.
extern int process_id(void) __attribute__((import_name("getpid")));
typedef long (*Callback)(long, long);
static long bias = 11;
static long *volatile ptr = &bias;
static long sum(long x, long y) { return x + y + *ptr; }
static Callback saved = sum;

Callback address(void) { return sum; }
int check(Callback host) {
    return process_id() > 0 && address() == saved && saved(1, 2) == 14 && host(7, 4) == 3;
}
