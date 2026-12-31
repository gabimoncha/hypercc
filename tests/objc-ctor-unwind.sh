#!/bin/bash
# Run from the repository root on Apple silicon.
set -euo pipefail
hc=$(cd "$(dirname "${1:?pass hypercc}")" && pwd)/$(basename "$1")
work=$(mktemp -d "${TMPDIR:-/tmp}/objc-ctor.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
cd "$work"
sdk=$(xcrun --sdk macosx --show-sdk-path)
cat > ctor.mm <<'EOF'
#import <Foundation/Foundation.h>
#include <initializer_list>
#include <mutex>
#include <stdlib.h>
static int held, order, dropped, made, allocated;
struct Lock {
    void lock() { ++held; }
    void unlock() { --held; }
};
static Lock mu;
@interface Probe : NSObject
@end
@implementation Probe
- (void)dealloc { ++dropped; }
@end
__attribute__((noinline)) static id bad() {
    [NSException raise:@"Failure" format:@"test"];
    return nil;
}
struct Base { ~Base() { order = order * 10 + 1; } };
struct Member { ~Member() { order = order * 10 + 2; } };
struct S : Base {
    std::lock_guard<Lock> lock;
    Member m;
    id owned, value;
    S(int mode) : lock(mu), owned([Probe new]), value(mode == 1 ? bad() : nil) {
        if (mode == 2) bad();
    }
    ~S() { order = order * 10 + 3; }
    static void *operator new(size_t n) { ++allocated; return malloc(n); }
    static void operator delete(void *p) { --allocated; free(p); }
    static void *operator new(size_t n, int tag) { allocated += tag; return malloc(n); }
    static void operator delete(void *p, int tag) { allocated -= tag; free(p); }
};
struct Element {
    int number;
    Element() : number(++made) { if (number == 3) bad(); }
    ~Element() { order = order * 10 + number; }
    static void *operator new[](size_t n) { ++allocated; return malloc(n); }
    static void operator delete[](void *p) { --allocated; free(p); }
};
struct Aggregate { Member m; id value; };
struct Entry {
    int number;
    Entry(int n) : number(n) { if (n == 3) bad(); }
    ~Entry() { order = order * 10 + number; }
};
static void consume(std::initializer_list<Entry>) {}
__attribute__((noinline)) static void construct(int mode) {
    if (mode < 3) { S s(mode); }
    if (mode == 3) { Element a[4]; }
    if (mode == 4) { Aggregate a{{}, bad()}; }
    if (mode == 5) { delete new S(2); }
    if (mode == 6) { delete[] new Element[4]; }
    if (mode == 7) { delete new (7) S(1); }
    if (mode == 8) { consume({1, 2, 3}); }
    if (mode == 9) { (void)::new S(2); }
    if (mode == 10) { (void)::new Element[4]; }
}
extern "C" int check() {
    for (int mode = 0; mode <= 10; ++mode) {
        order = dropped = made = 0;
        bool caught = false;
        @autoreleasepool {
            @try { construct(mode); }
            @catch (NSException *e) { caught = [e.name isEqual:@"Failure"]; }
        }
        if (caught != (mode != 0)) return 10 + mode;
        if (held) return 20 + mode;
        if (order != (mode == 0 ? 321 : mode == 4 ? 2 : 21)) return 30 + mode;
        if (dropped != (mode < 3 || mode == 5 || mode == 7 || mode == 9)) return 40 + mode;
        if (allocated) return 50 + mode;
    }
    return 0;
}
EOF
cat > host.cpp <<'EOF'
extern "C" int check();
int main() { return check(); }
EOF
xcrun clang++ -isysroot "$sdk" -c host.cpp -o host.o
export FTLC_VERIFY_IR=1
for opt in -O0 -O3; do
    flags=(-isysroot "$sdk" "$opt" -fobjc-arc -std=c++20)
    xcrun clang++ "${flags[@]}" -fobjc-arc-exceptions ctor.mm host.o -framework Foundation -o reference
    ./reference
    for abi in bundled sdk; do
        extra=()
        if [[ $abi == sdk ]]; then extra=(--abi=itanium -c -stdlib=libc++); fi
        "$hc" --cache=off -j2 --emit-macho=arm64-macos "${flags[@]}" ${extra[@]+"${extra[@]}"} ctor.mm -o ctor.o
        if [[ $abi == sdk ]]; then
            # Only the failed global new expressions call these operators.
            xcrun nm -u ctor.o > imports
            for symbol in __Znwm __ZdlPv __Znam __ZdaPv; do grep -qx "$symbol" imports; done
        fi
        xcrun clang++ ctor.o host.o -framework Foundation -o ctor
        ./ctor
    done
done
echo "Native Objective-C++ constructor unwind passed"
