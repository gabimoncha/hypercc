#!/bin/bash
# Apple silicon macOS. A mutable reference must borrow the original ARC slot.
set -euo pipefail
hc=$(cd "$(dirname "${1:?pass hypercc}")" && pwd)/$(basename "$1")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
export FTLC_VERIFY_IR=1
sdk=$(xcrun --sdk macosx --show-sdk-path)
cat > slots.mm <<'MM'
#import <Foundation/Foundation.h>
#include <utility>
static int live;
@interface Token : NSObject @end
@implementation Token
- (instancetype)init { self = [super init]; if (self) ++live; return self; }
- (void)dealloc { --live; }
@end
static Token *global;
static void reset(Token *__strong &p) { p = nil; }
static void resetMoved(Token *__strong &&p) { p = nil; }
static void replaceMoved(Token *__strong &&p) { p = [Token new]; }
static Token *__strong &slot(Token *__strong &p) { return p; }
static void resetId(id __strong &p) { p = nil; }
static void clearBorrowed(id &p) { p = nil; }
static void both(Token *__strong &p, Token *__strong &q) { reset(p); slot(q) = nil; }
template<class... Ts> static void relay(Ts&&... args) { both(std::forward<Ts>(args)...); }
extern "C" int run(void) {
    @autoreleasepool {
        Token *b = [Token new];
        if (&slot(b) != &b) return 1;
        reset(b);
        if (b || live) return 2;
        b = [Token new];
        slot(b) = nil;
        if (b || live) return 3;
        global = [Token new];
        if (&slot(global) != &global) return 4;
        reset(global);
        if (global || live) return 5;
        b = [Token new];
        Token *__strong &alias = b;
        if (&alias != &b) return 6;
        resetMoved(std::move(alias));
        if (b || live) return 7;
        b = [Token new];
        global = [Token new];
        relay(b, global);
        if (b || global || live) return 8;
        id local = [Token new];
        resetId(local);
        if (local || live) return 9;
        __autoreleasing id borrowed = @"borrowed";
        clearBorrowed(borrowed);
        if (borrowed) return 10;
        resetMoved([Token new]);
        replaceMoved([Token new]);
        replaceMoved(nil);
        if (live) return 11;
        {
            Token *__strong &&temporary = [Token new];
            if (!temporary || live != 1) return 12;
            temporary = [Token new];
            if (live != 1) return 13;
        }
    }
    return live;
}
MM
cat > mismatch.mm <<'MM'
#import <Foundation/Foundation.h>
static void clear(NSObject *PARAM &p) { p = nil; }
void bad(void) { NSObject *SLOT value = nil; clear(value); }
MM
echo 'extern "C" int run(void); int main() { return run(); }' > main.cpp
base=(-isysroot "$sdk" -std=c++20 -fobjc-arc)
for mode in clang bundled sdk; do
    flags=("$hc" --cache=off -j1 --emit-macho=arm64-macos)
    if [[ $mode == clang ]]; then flags=(xcrun clang++ -arch arm64 -c); fi
    if [[ $mode == sdk ]]; then flags+=(--abi=itanium -c -stdlib=libc++); fi
    for level in -O0 -O3; do
        "${flags[@]}" "${base[@]}" "$level" slots.mm -o slots.o
        xcrun clang++ -arch arm64 main.cpp slots.o -framework Foundation -o run
        ./run
        echo "$mode $level passed"
    done
    for pair in : __weak: __unsafe_unretained: __autoreleasing: __strong:__weak __strong:__unsafe_unretained __strong:__autoreleasing; do
        if "${flags[@]}" "${base[@]}" "-DPARAM=${pair%:*}" "-DSLOT=${pair#*:}" mismatch.mm -o bad.o >log 2>&1; then
            echo "$mode accepted mismatched parameter and slot ownership ($pair)" >&2
            exit 1
        fi
        grep -Eq 'different ownership|no matching function|cannot bind non-const lvalue reference' log || { cat log; exit 1; }
    done
done
