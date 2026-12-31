#!/bin/bash
# Run Mach-O objects from a multithreaded Clang host on Apple silicon.
set -euo pipefail
hc=$(cd "$(dirname "${1:?pass hypercc}")" && pwd)/$(basename "$1")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
adapter="$work/closed.o"
xcrun clang++ -std=c++20 -arch arm64 -mmacosx-version-min=11 -c src/os/macos/closed.cpp -o "$adapter"
cd "$work"
export FTLC_VERIFY_IR=1
sdk=$(xcrun --sdk macosx --show-sdk-path)
cat > clocks.mm <<'MM'
#include <chrono>
extern "C" long steady() { return std::chrono::steady_clock::now().time_since_epoch().count(); }
extern "C" long wall() { return std::chrono::system_clock::now().time_since_epoch().count(); }
MM
cat > lock.mm <<'MM'
#include <mutex>
extern "C" int increment() {
    static std::mutex guard;
    static int counter;
    std::lock_guard<std::mutex> lock(guard);
    return ++counter;
}
MM
cat > count.m <<'M'
#include <stdatomic.h>
long next(void) {
    static _Atomic long count;
    return atomic_fetch_add_explicit(&count, 1, memory_order_relaxed);
}
M
cat > main.cpp <<'CPP'
#include <thread>
#include <time.h>
extern "C" long steady(), wall(), next();
extern "C" int increment();
int main() {
    auto a = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);
    auto b = steady();
    if (b < a || b > clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW)) return 1;
    a = clock_gettime_nsec_np(CLOCK_REALTIME);
    b = wall();
    if (b < a || b > clock_gettime_nsec_np(CLOCK_REALTIME)) return 2;
    auto work = [] { for (int i = 0; i < 10000; ++i) { increment(); next(); } };
    std::thread other(work);
    work();
    other.join();
    return increment() != 20001 || next() != 20000;
}
CPP
for level in 0 3; do
    for file in clocks.mm lock.mm count.m; do
        "$hc" --cache=off --emit-macho=arm64-macos -isysroot "$sdk" -fobjc-arc "-O$level" "$file" -o "${file%.*}.o"
    done
    xcrun clang++ -isysroot "$sdk" -arch arm64 -std=c++20 "-O$level" main.cpp clocks.o lock.o count.o "$adapter" -o run
    ./run
done
echo "Objective-C host runtime tests passed"
