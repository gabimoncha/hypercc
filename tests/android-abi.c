// Compiled by hypercc. The Clang peer deliberately leaves unused register bits set.
typedef short (*Callback)(signed char, unsigned short, unsigned);
extern _Bool YGNodeHasBaselineFunc(void*) __attribute__((import_name("YGNodeHasBaselineFunc")));
extern signed char byte_result(void) __attribute__((import_name("byte_result")));
extern unsigned short half_result(void) __attribute__((import_name("half_result")));
extern unsigned word_result(void) __attribute__((import_name("word_result")));
extern short peer(signed char, unsigned short, unsigned) __attribute__((import_name("peer")));

unsigned long widen(unsigned x) { return x; }
int from_short(short x) { return x; }
long from_byte(signed char x) { return x; }
unsigned long from_half(unsigned short x) { return x; }
_Bool has(void *node) { return YGNodeHasBaselineFunc(node); }
signed char forward_byte(void) { return byte_result(); }
unsigned short forward_half(void) { return half_result(); }
unsigned forward_word(void) { return word_result(); }

static short callback(signed char a, unsigned short b, unsigned c) {
    return a == -3 && b == 65530 && (unsigned long)c == 0x80000002ul ? -42 : 7;
}
Callback get_callback(void) { return __builtin_ftl_callback(callback); }
short invoke(Callback f) { return f(-3, 65530, 0x80000002u); }
typedef signed char (*ByteFn)(signed char);
typedef unsigned (*WordFn)(unsigned);
static signed char byte_cb(signed char x) { return x == -3 ? -4 : 7; }
static unsigned word_cb(unsigned x) { return x + 1; }
ByteFn get_byte(void) { return byte_cb; }
WordFn get_word(void) { return word_cb; }
signed char invoke_byte(ByteFn f) { return f(-3); }
unsigned invoke_word(WordFn f) { return f(0x80000002u); }
int imports(void) {
    return !YGNodeHasBaselineFunc(0) && YGNodeHasBaselineFunc((void*)1) &&
           byte_result() == -3 && half_result() == 65530 &&
           (unsigned long)word_result() == 0x80000002ul && peer(-3, 65530, 0x80000002u) == -42;
}

typedef int (*Unary)(int);
struct Ops { Unary f; };
struct Nested { long tag; struct Ops ops[2]; };
static int twice(int x) { return x * 2; }
static int thrice(int x) { return x * 3; }
// A unix VFS stores heterogeneously typed functions in erased slots.
typedef void (*Erased)(void);
static struct { Erased method; } methods[] = {{(Erased)twice}, {(Erased)thrice}};
typedef unsigned long (*Wide)(long, long, long, long, long, long, long, long, unsigned);
unsigned long dispatch_wide(Wide f, unsigned n) { return f(1, 2, 3, 4, 5, 6, 7, 8, n); }
unsigned long stack_word(long a, long b, long c, long d, long e, long f, long g, long h, unsigned i) {
    return a + b + c + d + e + f + g + h + (unsigned long)i;
}
static const Unary fixed = twice;
static const struct Ops fixed_ops = { twice };
static Unary scalar_copy = fixed;
static Unary member_copy = fixed_ops.f;
static struct Ops nested_copy = { fixed_ops.f };
static const struct Nested choices = { 1, { { twice }, { thrice } } };
static const Unary alias = choices.ops[1].f;
static Unary chained_copy = alias;
static unsigned long address_bits = (unsigned long)fixed;
static struct Ops ops = (struct Ops){ twice };
static struct Nested table[] = {
    (struct Nested){ 1, { (struct Ops){ thrice }, (struct Ops){ twice } } },
    (struct Nested){ 2, { (struct Ops){ twice }, (struct Ops){ thrice } } }
};
int copied(int i) {
    if (((Unary)methods[i].method)(7) != (i ? 21 : 14)) return 0;
    // Check address identity before calling so a leaked dispatcher ID fails cleanly.
    if (__builtin_ftl_callback(scalar_copy) != twice || __builtin_ftl_callback(thrice) != thrice)
        return 0;
    if (scalar_copy != twice || member_copy != twice || nested_copy.f != twice || chained_copy != thrice)
        return 0;
    if ((Unary)address_bits != twice) return 0;
    if (scalar_copy(6) != 12 || member_copy(6) != 12 || nested_copy.f(6) != 12 || chained_copy(6) != 18)
        return 0;
    if (ops.f != twice || table[i].ops[i].f != thrice ||
        table[i].ops[1-i].f != twice) return 0;
    return ops.f(6) == 12 && table[i].ops[i].f(7) == 21;
}
