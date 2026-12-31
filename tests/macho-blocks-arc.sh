#!/bin/bash
# Apple silicon macOS. Compare ARC captures against Clang and the real Blocks runtime.
set -euo pipefail
cc=${1:?pass hypercc}
tmp=$(mktemp -d "${TMPDIR:-/tmp}/arc-blocks.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
export FTLC_VERIFY_IR=1 FTLC_NOCACHE=1
sdk=$(xcrun --sdk macosx --show-sdk-path)
flags=(-fobjc-arc -fblocks -isysroot "$sdk")
cat > "$tmp/module.m" <<'EOF'
#import <Foundation/Foundation.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef int (^Read)(void);
extern int observe(id __strong *slot, __attribute__((noescape)) Read b);
extern int live(void);
extern id newProbe(void) __attribute__((ns_returns_retained));
int lifetime(int take) {
    id x = newProbe();
    int result = take ? observe(&x, ^{ return x != nil ? live() : 0; }) : 0;
    return result;
}
int nested(NSString *s, int n) {
    return ^{ return ^{ return (int)[s length] + n; }(); }();
}
int once(NSString *s) {
    static int value;
    static dispatch_once_t token;
    dispatch_once(&token, ^{ value = (int)[s length]; });
    return value;
}
int enumerate(NSArray<NSString *> *list, NSString *prefix) {
    __block int sum = 0;
    [list enumerateObjectsUsingBlock:^(NSString *item, NSUInteger idx, BOOL *stop) {
        sum += (int)[item length] + (int)[prefix length];
        if (idx == 1) *stop = YES;
    }];
    return sum;
}
int replace(dispatch_queue_t q) {
    __block id x = newProbe();
    dispatch_sync(q, ^{ x = newProbe(); });
    int result = live();
    dispatch_sync(q, ^{ x = nil; });
    return result * 10 + live();
}
#ifdef __cplusplus
}
#endif
EOF
cp "$tmp/module.m" "$tmp/module.mm"
cat > "$tmp/host.m" <<'EOF'
#import <Foundation/Foundation.h>
#include <assert.h>
#include <stdio.h>
typedef int (^Read)(void);
extern int lifetime(int), nested(NSString *, int), once(NSString *);
extern int enumerate(NSArray<NSString *> *, NSString *), replace(dispatch_queue_t);
static int count;
@interface Probe : NSObject @end
@implementation Probe
- (void)dealloc { count--; }
@end
id newProbe(void) __attribute__((ns_returns_retained));
id newProbe(void) { count++; return [Probe new]; }
int live(void) { return count; }
int observe(id __strong *slot, __attribute__((noescape)) Read b) {
    *slot = nil;
    assert(count == 1);
    return b() + b();
}
int main(void) {
    @autoreleasepool {
        assert(lifetime(1) == 2 && count == 0);
        assert(lifetime(0) == 0 && count == 0);
        assert(nested(@"abc", 39) == 42);
        assert(once(@"hello") == 5 && once(@"x") == 5);
        assert(enumerate(@[@"a", @"bc", @"skip"], @"..") == 7);
        assert(replace(dispatch_queue_create("test", DISPATCH_QUEUE_SERIAL)) == 10 && count == 0);
    }
    assert(count == 0);
    puts("ARC captures passed");
}
EOF
for lang in m mm; do
    for level in 0 3; do
        xcrun clang "${flags[@]}" "-O$level" -c "$tmp/host.m" -o "$tmp/host.o"
        for compiler in clang hypercc; do
            echo "$compiler .$lang -O$level"
            if [[ $compiler == clang ]]; then
                xcrun clang "${flags[@]}" "-O$level" -c "$tmp/module.$lang" -o "$tmp/module.o"
            else
                "$cc" --emit-macho=arm64-macos "${flags[@]}" "-O$level" "$tmp/module.$lang" -o "$tmp/module.o"
            fi
            xcrun clang++ "$tmp/host.o" "$tmp/module.o" -framework Foundation -Wl,-dead_strip -o "$tmp/test"
            "$tmp/test"
        done
    done
    reject() {
        printf '%s\n' '#import <Foundation/Foundation.h>' 'typedef int (^Read)(void);' \
            '#ifdef __cplusplus' 'extern "C"' '#endif' "$1" > "$tmp/bad.$lang"
        if "$cc" --emit-macho=arm64-macos "${flags[@]}" -O3 "$tmp/bad.$lang" -o "$tmp/bad.o" > "$tmp/err" 2>&1; then
            echo "unexpected success: $1" >&2
            exit 1
        fi
        grep -Eq "error: .*($2)" "$tmp/err" || { cat "$tmp/err"; exit 1; }
    }
    reject 'int f(void) { __block static int x; return ^{ return x; }(); }' 'automatic variable'
    if [[ $lang == mm ]]; then
        reject 'int f(void) { __block int x = 1; return [x] { return x; }(); }' 'cannot capture'
        reject 'int f(void) { __block int x = 1; return [&] { return x; }(); }' 'cannot capture'
    fi
done
