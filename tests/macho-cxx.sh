#!/bin/bash
# Apple silicon macOS, with Xcode command line tools.
set -euo pipefail
cc=${1:?usage: bash tests/macho-cxx.sh /path/to/hypercc}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export FTLC_VERIFY_IR=1 FTLC_NOCACHE=1
cat > "$tmp/module.cpp" <<'EOF'
#include <cmath>
#include <limits>
constexpr float missing = std::numeric_limits<float>::quiet_NaN();
constexpr double step = 0.125;
namespace detail {
template<class T> T integer(T value) { return std::trunc(value); }
}
extern "C" int adjust(int) __attribute__((import_name("host_adjust")));
extern "C" __attribute__((export_name("native_number")))
double number(double x, int n) {
    return n == 0 ? missing : detail::integer(x) + step * adjust(n);
}
EOF
cat > "$tmp/host.c" <<'EOF'
#include <math.h>
extern double native_number(double, int);
int host_adjust(int n) { return n * 2; }
int main(void) {
    return !isnan(native_number(42, 0)) || native_number(-2.75, -1) != -2.25 ||
           native_number(2.75, 4) != 3 || !isinf(native_number(INFINITY, 2));
}
EOF
for level in 0 3; do
    "$cc" --emit-macho=arm64-macos --macho-cxx "-O$level" "$tmp/module.cpp" -o "$tmp/good.o"
    xcrun nm -g "$tmp/good.o" | grep ' T _native_number$'
    xcrun otool -rv "$tmp/good.o" | grep 'BR26.*_host_adjust$'
    xcrun clang -arch arm64 "$tmp/host.c" "$tmp/good.o" -o "$tmp/test"
    "$tmp/test"
done

reject() {
    local reason=$1
    shift
    if "$cc" "$@" -o "$tmp/bad.o" > "$tmp/log" 2>&1; then
        echo "accepted invalid input ($reason)" >&2
        exit 1
    fi
    grep -E -- "$reason" "$tmp/log" || { cat "$tmp/log"; exit 1; }
    test ! -e "$tmp/bad.o"
}
reject 'requires --macho-cxx' --emit-macho=arm64-macos "$tmp/module.cpp"
reject 'requires --emit-macho' --macho-cxx "$tmp/module.cpp"
bad() {
    printf '%s\n' '#define EXPORT extern "C" __attribute__((export_name("f")))' "$2" > "$tmp/bad.cpp"
    for level in 0 3; do
        reject "$1" --emit-macho=arm64-ios-simulator --macho-cxx "-O$level" "$tmp/bad.cpp"
    done
}
bad 'extern "C"' '__attribute__((export_name("f"))) int f() { return 1; }'
bad 'extern "C"' 'int g() __attribute__((import_name("g"))); EXPORT int f() { return g(); }'
bad 'overloaded' 'EXPORT int f(int x) { return x; } extern "C" __attribute__((export_name("g"))) double f(double x) { return x; }'
bad 'flat C signature' 'EXPORT int f(int& a) { return a; }'
bad 'flat C signature' 'struct S { int x; }; EXPORT int f(S* s) { return s->x; }'
bad 'flat C signature' 'struct S { int x; }; EXPORT int f(S s) { return s.x; }'
bad 'flat C signature' 'enum class E { X }; EXPORT int f(E e) { return int(e); }'
bad 'flat C signature' 'struct S { int x; }; EXPORT int f(int S::*) { return 0; }'
bad 'flat C signature' 'EXPORT int f(int a, ...) { return a; }'
bad 'flat C signature' 'EXPORT int f(void (*cb)()) { return cb != nullptr; }'
bad 'flat C signature' 'using F = int (*)(); EXPORT F f() { return nullptr; }'
bad 'without main' 'EXPORT int f() { return 1; } int main() { return f(); }'
bad 'initializ' 'EXPORT int f() { return 3; } int g = f();'
bad 'runtime|exception|does not support indirect calls' 'EXPORT int f(int n) { if (n) throw n; return 0; }'
bad 'text only|global' 'constexpr float x = 1; EXPORT const float *f() { return &x; }'
bad 'text only|global' 'const volatile double x = 1; EXPORT double f() { return x; }'
bad 'text only|global|TLS' 'thread_local volatile float x; EXPORT float f() { return x; }'
bad 'virtual dispatch' 'struct B { virtual int g(int x) { return x; } }; EXPORT int f(void* p) { return static_cast<B*>(p)->g(3); }'
bad 'runtime function address' $'#include <cstdlib>\nEXPORT void* f() { return (void*)&::free; }'
bad 'runtime function address' $'#include <cmath>\nEXPORT unsigned long f() { return (unsigned long)&::trunc; }'
bad 'runtime function address' $'#include <cstdlib>\nextern "C" void reg(void*) __attribute__((import_name("reg"))); EXPORT void f() { reg((void*)&std::free); }'
cat > "$tmp/atomic.cpp" <<'EOF'
#include <atomic>
extern "C" __attribute__((export_name("f"))) int f(int* p) {
    return std::atomic_ref<int>(*p).fetch_add(1);
}
EOF
for level in 0 3; do
    reject LSE --emit-macho=arm64-ios --macho-cxx "-O$level" "$tmp/atomic.cpp"
done

# Normal C++ executables still own initialization and the runtime.
echo 'int twice(int x) { return 2*x; } int v = twice(3); int main() { return v != 6; }' > "$tmp/main.cpp"
"$cc" "$tmp/main.cpp" -o "$tmp/normal"
"$tmp/normal"
echo "Mach-O freestanding C++ tests passed"
