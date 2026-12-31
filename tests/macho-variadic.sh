#!/bin/bash
# A Clang caller supplies Darwin's unnamed arguments on the stack.
set -euo pipefail
cc=${1:?pass the Apple arm64 compiler}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
sdk=$(xcrun --sdk macosx --show-sdk-path)
cat > "$tmp/api.h" <<'EOF'
struct Values { long a, b, c; };
long sum(double scale, int bias, ...);
Values values(long first, ...);
EOF
cat > "$tmp/export.cpp" <<'EOF'
#include "api.h"
#include <stdarg.h>
long sum(double scale, int bias, ...) {
    va_list ap;
    va_start(ap, bias);
    long a = va_arg(ap, int);
    double b = va_arg(ap, double);
    const long* c = va_arg(ap, const long*);
    va_end(ap);
    return bias + a + long(scale * b) + *c;
}
Values values(long first, ...) {
    va_list ap;
    va_start(ap, first);
    long b = va_arg(ap, long);
    long c = va_arg(ap, long);
    va_end(ap);
    return {first, b, c};
}
EOF
cat > "$tmp/peer.cpp" <<'EOF'
#include "api.h"
int main() {
    const long v = 11;
    Values r = values(10, -70L, 123L);
    return sum(4, 8, 13, 2.5, &v) != 42 || r.a != 10 || r.b != -70 || r.c != 123;
}
EOF
cat > "$tmp/bad.cpp" <<'EOF'
void full(int, int, int, int, int, int, int, int, ...) {}
EOF
for level in -O0 -O3; do
    flags=(--abi=itanium -c -std=c++20 -stdlib=libc++ -isysroot "$sdk" "$level")
    FTLC_VERIFY_IR=1 "$cc" "${flags[@]}" "$tmp/export.cpp" -o "$tmp/export.o"
    xcrun --sdk macosx clang++ -arch arm64 -std=c++20 "$level" "$tmp/peer.cpp" "$tmp/export.o" -o "$tmp/test"
    "$tmp/test"
    if "$cc" "${flags[@]}" "$tmp/bad.cpp" -o "$tmp/bad.o" > "$tmp/err" 2>&1; then exit 1; fi
    grep -q 'needs a free integer register' "$tmp/err"
    echo "Apple variadic C++ calls passed $level"
done
