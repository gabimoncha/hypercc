#!/bin/bash
# Run from the repository root on Apple silicon.
set -euo pipefail
hc=$(cd "$(dirname "${1:?pass hypercc}")" && pwd)/$(basename "$1")
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
sdk=$(xcrun --sdk macosx --show-sdk-path)
cp tests/objc/exceptions.m "$work/"
sed 's/^int run(void)/extern "C" int run(void)/' tests/objc/exceptions.m > "$work/exceptions.mm"
xcrun clang -c tests/objc/host.c -o "$work/host.o"
xcrun clang++ -std=c++20 -fno-exceptions -c src/os/macos/closed.cpp -o "$work/closed.o"
cd "$work"
# A header template mentioning exception_ptr must not enable private C++
# exceptions in the bundled vector's length check. The same applies to a
# legacy nonthrowing declaration. Exercise both heap growth and failure.
cat > vector.mm <<'EOF'
#import <Foundation/Foundation.h>
#include <exception>
#include <vector>
template<class Error> void unused(Error e) {
    std::rethrow_exception(std::make_exception_ptr(e));
}
void nonthrowing() throw();
extern "C" int resizeBuffer(unsigned long n) {
    unichar stack[256];
    std::vector<unichar> heap;
    unichar *chars = stack;
    if (n > 256) {
        heap.resize(n);
        chars = heap.data();
        if (heap.size() != n || chars[n-1] != 0) return 1;
    }
    @try {
        [@"abcd" getCharacters:chars range:NSMakeRange(0, 4)];
        return chars[0] != 'a' || chars[3] != 'd';
    } @catch (NSException *e) {
        return 2;
    }
}
EOF
cat > vector-host.c <<'EOF'
#include <signal.h>
#include <unistd.h>
int resizeBuffer(unsigned long);
static void terminated(int sig) { _exit(0); }
int main(int argc, char **argv) {
    if (argc > 1) {
        signal(SIGABRT, terminated);
        resizeBuffer(~0UL);
        return 3;
    }
    return resizeBuffer(256) || resizeBuffer(257) || resizeBuffer(4096);
}
EOF
xcrun clang -c vector-host.c -o vector-host.o
for opt in -O0 -O3; do
    FTLC_VERIFY_IR=1 "$hc" --cache=off -j2 --emit-macho=arm64-macos -isysroot "$sdk" \
        "$opt" -fobjc-arc vector.mm -o vector.o
    xcrun clang++ vector-host.o vector.o closed.o -framework Foundation -o vector
    ./vector
    ./vector oversized 2> overflow.log
    grep -q 'length_error' overflow.log
    for src in exceptions.m exceptions.mm; do
        for arc in -fobjc-arc -fno-objc-arc; do
            echo "$src $opt $arc"
            FTLC_VERIFY_IR=1 "$hc" --cache=off -j2 --emit-macho=arm64-macos -isysroot "$sdk" \
                "$opt" "$arc" "$src" -o test.o
            xcrun clang host.o test.o -framework Foundation -o test
            ./test
        done
    done
done
echo "Native Objective-C exceptions passed"
