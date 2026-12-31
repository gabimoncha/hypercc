#!/bin/bash
# Apple silicon macOS. Exercise the real Blocks runtime and the SDK dispatch_once fast path.
set -euo pipefail
cc=${1:?usage: bash tests/macho-blocks.sh /path/to/hypercc}
tmp=$(mktemp -d "${TMPDIR:-/tmp}/macho-blocks.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
export FTLC_VERIFY_IR=1 FTLC_NOCACHE=1
sdk=$(xcrun --sdk macosx --show-sdk-path)
flags=(--emit-macho=arm64-macos -fblocks -isysroot "$sdk")
cat > "$tmp/module.m" <<'EOF'
#include <dispatch/dispatch.h>
#import <Foundation/Foundation.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef int (^Transform)(int);
typedef double (^Mix)(int, double);
typedef long (^Wide)(long, long, long, long, long, long, long, long);
extern Transform next_block(void);
extern int borrowed(__attribute__((noescape)) Transform b);
extern int observe(int);
static int state;
static Transform global = ^int(int x) { return x * 2; };
Transform make_global(void) { return ^(int x) { return observe(x) + 1; }; }
int run_block(Transform b, int n) { return b(n); }
int run_global(int n) { return global(n); }
int run_local(int n) { Transform b = ^(int x) { return 7 + x; }; return b(n); }
int run_next(int n) { return next_block()(n); }
double run_mix(Mix b) { return b(3, 0.5); }
Mix make_mix(void) { return ^double(int a, double b) { return a + b; }; }
long run_wide(Wide b) { return b(1, 2, 3, 4, 5, 6, 7, 8); }
long run_full(long (^b)(long, long, long, long, long, long, long)) { return b(1, 2, 3, 4, 5, 6, 7); }
Wide make_wide(void) {
    return ^(long a, long b, long c, long d, long e, long f, long g, long h) {
        return a + b + c + d + e + f + g + h * 10;
    };
}
int run_once(int x) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{ state = x; });
    return state;
}
int run_once_global(void) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{ state++; });
    return state;
}
int run_borrow(int x) { return borrowed(^(int y) { return x + y; }); }
int run_now(int n, int *out) { return ^(int x) { *out = n; return n + x; }(4); }
int run_nested(int n) { return ^{ return ^{ return n + 4; }(); }(); }
int run_byref(int n) {
    __block int count = n;
    ^{ ^{ ++count; }(); }();
    ^{ count += 3; }();
    return count;
}
int run_snapshot(int n) {
    int *p = &n;
    return ^{ *p = 99; return n; }();
}
#ifdef __cplusplus
}
#endif
EOF
cp "$tmp/module.m" "$tmp/module.mm"

cat > "$tmp/host.m" <<'EOF'
#include <assert.h>
#include <Block.h>
#include <string.h>
#include <stdio.h>
typedef int (^Transform)(int);
typedef double (^Mix)(int, double);
extern Transform make_global(void);
extern int run_block(Transform, int);
extern int run_global(int);
extern int run_local(int);
extern int run_next(int);
extern double run_mix(Mix);
extern Mix make_mix(void);
typedef long (^Wide)(long, long, long, long, long, long, long, long);
extern long run_wide(Wide);
extern long run_full(long (^)(long, long, long, long, long, long, long));
extern Wide make_wide(void);
extern int run_once(int);
extern int run_once_global(void);
extern int run_borrow(int);
extern int run_now(int, int *);
extern int run_nested(int);
extern int run_byref(int);
extern int run_snapshot(int);
static int calls;
Transform next_block(void) { ++calls; return ^(int a) { return a - 1; }; }
int observe(int x) { return x * 3; }
struct descriptor { unsigned long reserved, size; const char *signature; };
struct layout { void *isa; unsigned flags, reserved; void *invoke; struct descriptor *desc; };
static void check_layout(const void *block, unsigned long size, const char *signature) {
    struct layout info;
    memcpy(&info, block, sizeof info);
    assert(info.isa && info.invoke && info.desc && info.reserved == 0);
    assert((info.flags & (1u << 30)) && !(info.flags & (1u << 25)));
    assert(info.desc->size == size && !strcmp(info.desc->signature, signature));
}
int borrowed(__attribute__((noescape)) Transform b) {
    check_layout(b, 36, "i12@?0i8");
    Transform copy = Block_copy(b);
    int result = b(3) + copy(4);
    Block_release(copy);
    return result;
}
int main(void) {
    Transform g = make_global();
    check_layout(g, 32, "i12@?0i8");
    check_layout(make_mix(), 32, "d20@?0i8d12");
    assert(g(3) == 10);
    Transform copy = Block_copy(g);
    assert(copy == g && copy(7) == 22);
    Block_release(copy);
    int captured = 17;
    assert(run_block(^(int x) { return x + captured; }, 25) == 42);
    assert(run_global(6) == 12);
    assert(run_local(15) == 22);
    assert(run_next(13) == 12 && calls == 1);
    assert(run_mix(^(int a, double b) { return a - b; }) == 2.5);
    assert(make_mix()(3, 0.75) == 3.75);
    assert(make_wide()(1, 2, 3, 4, 5, 6, 7, 8) == 108);
    assert(run_full(^(long a, long b, long c, long d, long e, long f, long g) {
        return a + b + c + d + e + f + g * 100;
    }) == 721);
    assert(run_wide(^(long a, long b, long c, long d, long e, long f, long g, long h) {
        return a + b + c + d + e + f + g + h * 100;
    }) == 828);
    assert(run_once(37) == 37 && run_once(91) == 37);
    assert(run_once_global() == 38 && run_once_global() == 38);
    assert(run_borrow(4) == 15);
    int out = 0;
    assert(run_now(12, &out) == 16 && out == 12);
    assert(run_nested(38) == 42);
    assert(run_byref(1) == 5);
    assert(run_snapshot(8) == 8);
    puts("blocks passed");
}
EOF

reject() {
    local reason=$1 code=$2
    cat > "$tmp/bad.$lang" <<EOF
#ifdef __cplusplus
extern "C" {
#endif
typedef int (^B)(void);
void keep(B);
$code
#ifdef __cplusplus
}
#endif
EOF
    if "$cc" "${flags[@]}" -O3 "$tmp/bad.$lang" -o "$tmp/bad.o" > "$tmp/error" 2>&1; then
        echo "accepted invalid block: $code" >&2
        exit 1
    fi
    grep -Eq "error: .*($reason)" "$tmp/error" || { cat "$tmp/error" >&2; exit 1; }
}

for lang in m mm; do
    for level in 0 3; do
        echo "Objective-C blocks .$lang -O$level"
        xcrun clang -arch arm64 -isysroot "$sdk" "-O$level" -Wall -Wextra -Werror -c "$tmp/host.m" -o "$tmp/host.o"
        for compiler in clang hypercc hypercc-arc; do
            case "$compiler" in
                clang) xcrun clang -arch arm64 -isysroot "$sdk" "-O$level" -c "$tmp/module.$lang" -o "$tmp/module.o" ;;
                hypercc*)
                    arc=-fno-objc-arc
                    if [[ $compiler == hypercc-arc ]]; then arc=-fobjc-arc; fi
                    "$cc" "${flags[@]}" "$arc" "-O$level" "$tmp/module.$lang" -o "$tmp/module.o"
                    xcrun otool -rv "$tmp/module.o" > "$tmp/relocs"
                    grep -q 'UNSIGND.*__NSConcreteGlobalBlock' "$tmp/relocs"
                    grep -q 'UNSIGND.*__NSConcreteStackBlock' "$tmp/relocs"
                    grep -q 'UNSIGND.*__objc_block_invoke' "$tmp/relocs"
                    grep -q 'BR26.*_dispatch_once' "$tmp/relocs"
                    ;;
            esac
            xcrun clang++ -arch arm64 -isysroot "$sdk" -Wl,-dead_strip "$tmp/host.o" "$tmp/module.o" -lobjc -o "$tmp/test"
            "$tmp/test"
        done
    done
    reject 'lives on the stack' 'B foo(int x) { return ^{ return x; }; }'
    reject 'read-only' 'int foo(int x) { return ^{ return ++x; }(); }'
    reject 'lives on the stack' 'B foo(void) { __block int x = 1; return ^{ return ++x; }; }'
    reject 'automatic variable' 'int foo(void) { __block static int n; return ^{ return n; }(); }'
    reject 'arguments to a block' 'int foo(B b) { return b(1); }'
    reject 'arguments to a block' 'int foo(void) { return ^(int x){ return x; }(); }'
    reject 'cannot convert|incompatible pointer' 'int foo(void) { B b = ^{ return 2.5; }; return b(); }'
    reject 'cannot capture the array' 'int foo(void) { int x[1] = {7}; return ^{ return x[0]; }(); }'
    reject 'inconsistent deduction' 'int foo(int x) { return ^{ if (x) return 7; return 3.14; }(); }'
    reject 'every path' 'int foo(int x) { return ^{ if (x) return 7; }(); }'
done
echo 'Mach-O block checks passed'
