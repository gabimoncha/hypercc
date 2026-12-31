#!/bin/bash
# Check aligned 16-byte atomics against a Clang peer on Apple silicon.
set -euo pipefail
hc=$(cd "$(dirname "${1:?pass hypercc}")" && pwd)/$(basename "$1")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
mac=$(xcrun --sdk macosx --show-sdk-path)
sim=$(xcrun --sdk iphonesimulator --show-sdk-path)
ios=$(xcrun --sdk iphoneos --show-sdk-path)
export FTLC_VERIFY_IR=1

cat > sizes.mm <<'EOF'
#import <CoreGraphics/CGGeometry.h>
#include <atomic>
static_assert(sizeof(std::atomic<CGSize>) == 16);
static_assert(alignof(std::atomic<CGSize>) == 16);
extern "C" CGSize cached(CGSize v, bool write) {
    static constinit std::atomic<CGSize> state;
    if (write) state.store(v, std::memory_order_relaxed);
    return state.load(std::memory_order_relaxed);
}
struct alignas(16) Pair { unsigned long lo, hi; };
extern "C" void put(void *p, Pair *v) { __atomic_store((Pair *)p, v, __ATOMIC_RELEASE); }
extern "C" void get(const void *p, Pair *v) { __atomic_load((const Pair *)p, v, __ATOMIC_ACQUIRE); }
EOF
cat > exchange.mm <<'EOF'
#include <atomic>
struct Pair { unsigned long lo, hi; };
static std::atomic<Pair> a;
extern "C" void swap_pair(Pair *p) { *p = a.exchange(*p); }
EOF
cat > nontrivial.mm <<'EOF'
#include <atomic>
struct Pair { unsigned long lo, hi; ~Pair() { lo = 0; } };
static std::atomic<Pair> a;
extern "C" void apply(Pair *p) { a.store(*p); }
EOF
cat > mismatch.m <<'EOF'
typedef struct { unsigned long lo, hi; } Pair;
void apply(Pair *p, unsigned long *v) { __atomic_load(p, v, __ATOMIC_ACQUIRE); }
EOF
cp mismatch.m mismatch.mm
cat > order.m <<'EOF'
typedef struct { unsigned long lo, hi; } Pair;
int check_order(void) {
    _Alignas(16) Pair cell;
    Pair in = {1, 2}, out;
    int calls = 0;
    __atomic_store(&cell, &in, (++calls, __ATOMIC_RELEASE));
    __atomic_load(&cell, &out, (++calls, __ATOMIC_ACQUIRE));
    return calls == 2 && out.lo == 1 && out.hi == 2;
}
EOF
cat > peer.cpp <<'EOF'
#include <CoreGraphics/CGGeometry.h>
#include <atomic>
#include <csignal>
#include <thread>
#include <unistd.h>
struct alignas(16) Pair { unsigned long lo, hi; };
extern "C" CGSize cached(CGSize, bool);
extern "C" void put(void *, Pair *);
extern "C" void get(const void *, Pair *);
extern "C" int check_order();
static void trapped(int) { _exit(0); }
int main(int argc, char **argv) {
    Pair v = {1, ~1UL}, cell = {};
    if (argc > 1) {
        alignas(16) unsigned char storage[32] = {};
        signal(SIGTRAP, trapped);
        if (*argv[1] == 'r') get(storage + 8, &v);
        else put(storage + 8, &v);
        return 1;
    }
    if (!check_order()) return 7;
    CGSize size = cached({}, false);
    if (size.width || size.height) return 2;
    cached({375.5, 812.25}, true);
    size = cached({}, false);
    if (size.width != 375.5 || size.height != 812.25) return 3;
    static const Pair fixed = {23, ~23UL};
    get(&fixed, &v);
    if (v.lo != 23 || v.hi != ~23UL) return 4;
    put(&cell, &v);
    Pair check;
    __atomic_load(&cell, &check, __ATOMIC_SEQ_CST);
    if (check.lo != 23 || check.hi != ~23UL) return 5;

    // Both compilers update the same object. A torn snapshot fails the complement check.
    std::atomic<int> ready{0};
    std::atomic<bool> torn{false};
    auto run = [&](bool peer) {
        ++ready;
        while (ready.load() != 2) {}
        for (unsigned long i = 1; i <= 50000; ++i) {
            unsigned long n = peer ? i : ~i;
            Pair next = {n, ~n}, seen;
            if (peer) {
                __atomic_store(&cell, &next, __ATOMIC_SEQ_CST);
                __atomic_load(&cell, &seen, __ATOMIC_SEQ_CST);
            } else {
                put(&cell, &next);
                get(&cell, &seen);
            }
            if (seen.lo != ~seen.hi) torn = true;
        }
    };
    std::thread other(run, true);
    run(false);
    other.join();
    return torn ? 6 : 0;
}
EOF

xcrun clang++ -isysroot "$mac" -arch arm64 -std=c++20 -O2 -c peer.cpp -o peer.o
for level in 0 3; do
    flags=(--cache=off -j1 -std=c++20 -fobjc-arc "-O$level")
    "$hc" "${flags[@]}" --emit-macho=arm64-ios-simulator -isysroot "$sim" sizes.mm -o sim.o
    "$hc" "${flags[@]}" --emit-macho=arm64-macos -isysroot "$mac" sizes.mm -o sizes.o
    for obj in sizes.o sim.o; do
        xcrun otool -tvV "$obj" > asm
        grep -Eq 'dmb[[:space:]]+ish' asm
        grep -Eq 'ldp[[:space:]]+x[0-9]+, x[0-9]+, \[x0\]' asm
        grep -Eq 'stp[[:space:]]+x[0-9]+, x[0-9]+, \[x0\]' asm
    done
    "$hc" --cache=off -j1 -fobjc-arc "-O$level" --emit-macho=arm64-macos order.m -o order.o
    xcrun clang++ -isysroot "$mac" -arch arm64 peer.o sizes.o order.o -o run
    ./run
    ./run read
    ./run write
    if "$hc" "${flags[@]}" --emit-macho=arm64-macos exchange.mm -o bad.o 2>log; then exit 1; fi
    grep -q '16-byte atomic read-modify-write' log || { cat log >&2; exit 1; }
    if "$hc" "${flags[@]}" --emit-macho=arm64-macos nontrivial.mm -o bad.o 2>log; then exit 1; fi
    grep -q 'trivially copyable' log || { cat log >&2; exit 1; }
    for src in mismatch.m mismatch.mm; do
        if "$hc" --cache=off -j1 "-O$level" --emit-macho=arm64-macos "$src" -o bad.o 2>log; then exit 1; fi
        grep -q 'matching value buffer' log || { cat log >&2; exit 1; }
    done
    if "$hc" "${flags[@]}" --emit-macho=arm64-ios -isysroot "$ios" sizes.mm -o bad.o 2>log; then exit 1; fi
    grep -q 'LSE2' log || { cat log >&2; exit 1; }
done
echo "Objective-C 16-byte atomic checks passed"
