#!/bin/bash
# Run from the repository root on Apple silicon.
set -euo pipefail
hc=$(cd "$(dirname "${1:?pass hypercc}")" && pwd)/$(basename "$1")
work=$(mktemp -d "${TMPDIR:-/tmp}/objc-unwind.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
cd "$work"
sdk=$(xcrun --sdk macosx --show-sdk-path)
cat > sync.m <<'EOF'
#import <Foundation/Foundation.h>
__attribute__((noinline)) static void locked(id key) {
    @synchronized (key) {
        [NSException raise:@"InsideLock" format:@"test"];
    }
}
#ifdef __cplusplus
extern "C"
#endif
int syncTest(int worker) {
    @autoreleasepool {
        id key = [NSObject class];
        if (worker) {
            @synchronized (key) { return 0; }
        }
        @try { locked(key); }
        @catch (NSException *e) { return [e.name isEqual:@"InsideLock"] ? 0 : 1; }
        return 2;
    }
}
EOF
cp sync.m sync.mm
cat > scope.mm <<'EOF'
#import <Foundation/Foundation.h>
#include <mutex>
#include <string.h>
static int trace;
struct Guard {
    ~Guard() { trace = trace * 10 + 3; }
};
struct Lock {
    void lock() { trace = trace * 10 + 1; }
    void unlock() { trace = trace * 10 + 2; }
};
__attribute__((noinline)) static void guarded(int c) {
    Guard guard;
    Lock lock;
    std::unique_lock<Lock> held(lock);
    // At -O3 the constant set can turn into an inline membership test.
    if (strchr("{[", c)) [NSException raise:@"InsideGuard" format:@"test"];
}
__attribute__((noinline)) static void boundary(bool consume) noexcept {
    if (consume) {
        @try { guarded('['); }
        @catch (NSException *e) { trace = trace * 10 + 4; }
    } else {
        [NSException raise:@"Escaped" format:@"test"];
    }
}
extern "C" int scopeTest(int mode) {
    @autoreleasepool {
        trace = 0;
        @try {
            if (mode == 0) guarded('{');
            else boundary(mode == 1);
        } @catch (NSException *e) {
            return mode == 0 && trace == 123 ? 0 : 3;
        }
        return mode == 1 && trace == 1234 ? 0 : 4;
    }
}
EOF
cat > host.cpp <<'EOF'
#include <exception>
#include <thread>
#include <unistd.h>
extern "C" int syncTest(int);
extern "C" int scopeTest(int);
int main(int argc, char **argv) {
    if (argc != 2) return 9;
    if (*argv[1] == 's') {
        if (syncTest(0)) return 5;
        int result = 6;
        alarm(3);
        std::thread worker([&] { result = syncTest(1); });
        worker.join();
        alarm(0);
        return result;
    }
    if (*argv[1] == 'n') {
        std::set_terminate([] { _exit(0); });
        scopeTest(2);
        return 7;
    }
    return scopeTest(*argv[1] == 'c');
}
EOF
xcrun clang++ -std=c++20 -c host.cpp -o host.o
export FTLC_VERIFY_IR=1
for opt in -O0 -O3; do
    flags=(--cache=off -j2 --emit-macho=arm64-macos -isysroot "$sdk" "$opt" -fobjc-arc)
    "$hc" "${flags[@]}" scope.mm -o scope.o
    for src in sync.m sync.mm; do
        "$hc" "${flags[@]}" "$src" -o sync.o
        xcrun clang++ host.o scope.o sync.o -framework Foundation -o host
        ./host sync
    done
    ./host destructor
    ./host consume
    ./host noexcept
done
echo "Native Objective-C unwind across scopes passed"
