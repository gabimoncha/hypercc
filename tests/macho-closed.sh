#!/bin/bash
set -euo pipefail
cc=${1:?usage: bash tests/macho-closed.sh /path/to/hypercc}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export FTLC_VERIFY_IR=1 FTLC_NOCACHE=1
flags=(--emit-macho=arm64-macos --macho-cxx --macho-closed)
cat > "$tmp/module.cpp" <<'EOF'
#ifdef __cpp_exceptions
#error closed modules must select the non-throwing implementation
#endif
#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdarg>
#include <string_view>
#include <vector>
static int report(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int n = vfprintf(stderr, fmt, args);
    va_end(args);
    return n;
}
static std::atomic<int> calls{0};
static std::atomic<long> total{0};
static int plus(int x) { return x + 1; }
static int minus(int x) { return x - 1; }
template<class F> static int invoke(F&& f, int n) {
    return static_cast<F&&>(f)(n);
}
static const char* volatile text = "zabc" + 1;
extern "C" __attribute__((export_name("angles"))) double angles(double x, float y) {
    return std::sin(x) + std::cos(x) + std::tan(x) + std::sin(y) + std::cos(y) + std::tan(y);
}
extern "C" __attribute__((export_name("compute"))) int compute(int n) {
    if (n == 1 && report("%s %d %.1f\n", "ok", n, 2.5) != 9) return -1;
    std::vector<int> v;
    for (int i = 0; i < n; ++i) v.push_back(i);
    // On arm64, std::find uses the runtime's vector search for long ranges.
    if (std::find(v.begin(), v.end(), n - 1) != v.end() - 1) return -1;
    int* entries[19] = {};
    entries[n % 19] = &v.back();
    if (std::find(entries, entries + 19, &v.back()) != entries + n % 19) return -1;
    unsigned char bytes[19] = {};
    bytes[n % 19] = 1;
    if (std::find(bytes, bytes + 19, 1) != bytes + n % 19) return -1;
    char first[65] = {}, second[65] = {};
    first[n % 65] = 1;
    if (std::string_view(first, 65) == std::string_view(second, 65)) return -1;
    std::string_view pattern("xxabxxabx");
    if (pattern.rfind("ab") != 6 || pattern.find_first_of("ab") != 2 || pattern.find_last_of("ab") != 7)
        return -1;
    auto apply = n % 2 ? plus : minus;
    if (std::bit_cast<decltype(apply)>(apply) != apply || std::bit_cast<unsigned>(n) != unsigned(n)) return -1;
    // Forward both a function lvalue and a function pointer lvalue.
    if (invoke(plus, n) != n + 1 || invoke(apply, n) != n + (n % 2 ? 1 : -1)) return -1;
    int was = -1; // First CAS always misses. Test updating the expected value.
    while (!calls.compare_exchange_weak(was, was + 1)) {}
    long old = total.load();
    if (!total.compare_exchange_strong(old, old + n) || old != n * (n - 1) / 2) return -1;
    return apply(v.back()) + text[was % 3];
}
EOF
cat > "$tmp/host.c" <<'EOF'
#include <math.h>
int compute(int);
double angles(double, float);
int main(void) {
    double x = 0.321;
    float y = -0.654f;
    if (angles(x, y) != sin(x) + cos(x) + tan(x) + sinf(y) + cosf(y) + tanf(y)) return 2;
    for (int i = 0; i < 1000; i++) {
        int n = i + 1;
        if (compute(n) != n - 1 + (n % 2 ? 1 : -1) + "abc"[i % 3]) return 1;
    }
}
EOF
for level in 0 3; do
    "$cc" "${flags[@]}" "-O$level" "$tmp/module.cpp" -o "$tmp/good.o"
    xcrun nm -uj "$tmp/good.o" > "$tmp/imports"
    for symbol in sin cos tan sinf cosf tanf; do grep -Fxq "_$symbol" "$tmp/imports"; done
    xcrun otool -rv "$tmp/good.o" > "$tmp/relocs"
    for kind in PAGE21 PAGOF12 UNSIGND; do grep -q "$kind" "$tmp/relocs"; done
    xcrun clang -arch arm64 -c "$tmp/host.c" -o "$tmp/host.o"
    xcrun clang++ -arch arm64 -std=c++17 "$tmp/host.o" "$tmp/good.o" src/os/macos/closed.cpp -Wl,-dead_strip -o "$tmp/test"
    "$tmp/test" 2> "$tmp/log"
    grep -Fxq 'ok 1 2.5' "$tmp/log"
    for arch in arm64-ios arm64-ios-simulator; do
        "$cc" "--emit-macho=$arch" --macho-cxx --macho-closed "-O$level" "$tmp/module.cpp" -o "$tmp/ios.o"
        xcrun otool -tv "$tmp/ios.o" > "$tmp/code"
        grep -q ldaxr "$tmp/code"
        grep -q stlxr "$tmp/code"
        if grep -Eq '[[:space:]]cas[a-z]*[[:space:]]|[[:space:]][wx]18([^0-9]|$)' "$tmp/code"; then exit 1; fi
    done
done

# Run each heap probe in its own process. A failing allocation or a second
# free during teardown can abort before the other cases have run.
cat > "$tmp/heap.cpp" <<'EOF'
#include <cstdint>
#include <cstdlib>
#include <new>
#include <vector>
#define EXPORT(name) extern "C" __attribute__((export_name(#name)))
struct alignas(64) Element { char data[64]; };
struct alignas(32) Small { char data[32]; };
EXPORT(alignment) int alignment(int n) {
    std::vector<Element> v;
    for (int i = 0; i < n; ++i) {
        v.push_back(Element{});
        if (reinterpret_cast<uintptr_t>(v.data()) & 63) return 1;
    }
    std::vector<Small> a;
    for (int i = 1; i < 32; ++i) {
        a.reserve(i);
        a.push_back(Small{});
        std::vector<Small> b = a;
        if ((reinterpret_cast<uintptr_t>(a.data()) | reinterpret_cast<uintptr_t>(b.data())) & 31) return 2;
    }
    return 0;
}
EXPORT(grow) int grow(int n) {
    std::vector<int> v;
    for (int i = 0; i < n; ++i) v.push_back(i);
    return v.back();
}
EXPORT(uneven) int uneven(unsigned long n) {
    void* p = ::operator new(n, std::align_val_t(32));
    int bad = !p || (reinterpret_cast<uintptr_t>(p) & 31);
    ::operator delete(p, std::align_val_t(32));
    return bad;
}
EXPORT(direct) int direct(unsigned long n) {
    void* p = aligned_alloc(32, n);
    int bad = !p || (reinterpret_cast<uintptr_t>(p) & 31);
    free(p);
    return bad || aligned_alloc(32, ~0UL) != nullptr || aligned_alloc(3, n) != nullptr;
}
#ifdef STANDALONE
int main() { return alignment(200) || grow(100) != 99 || uneven(40) || direct(40); }
#endif
EOF
cat > "$tmp/teardown.cpp" <<'EOF'
#include <cstdlib>
#include <thread>
extern "C" int alignment(int), grow(int), uneven(unsigned long), direct(unsigned long);
static void check() { if (grow(100) != 99) std::abort(); }
struct Late {
    bool active = false;
    ~Late() { if (active) check(); }
};
static Late global;
static thread_local Late local;
int main(int, char** argv) {
    switch (argv[1][0]) {
        case 'v': return alignment(200);
        case 'n': return uneven(40);
        case 'a': return direct(40);
        case 'g': global.active = true; check(); return 0;
        case 't': std::thread([] { local.active = true; check(); }).join(); return 0;
    }
    return 1;
}
EOF
failed=0
for level in 0 3; do
    "$cc" "-O$level" -DSTANDALONE "$tmp/heap.cpp" -o "$tmp/standalone"
    "$tmp/standalone"
    "$cc" "${flags[@]}" "-O$level" "$tmp/heap.cpp" -o "$tmp/heap.o"
    xcrun clang++ -arch arm64 -std=c++17 -fno-exceptions "-O$level" "$tmp/teardown.cpp" \
        "$tmp/heap.o" src/os/macos/closed.cpp -o "$tmp/heap"
    for probe in vector new aligned_alloc global thread; do
        "$tmp/heap" "$probe" || { echo "failed: $probe -O$level" >&2; failed=1; }
    done
done
test "$failed" = 0

reject() {
    local reason=$1
    printf '%s\n' '#define EXPORT extern "C" __attribute__((export_name("f")))' "$2" > "$tmp/bad.cpp"
    for level in 0 3; do
        if "$cc" "${flags[@]}" "-O$level" "$tmp/bad.cpp" -o "$tmp/bad.o" > "$tmp/log" 2>&1; then
            echo "unexpectedly accepted $2" >&2
            exit 1
        fi
        grep -Fq -- "$reason" "$tmp/log" || { cat "$tmp/log"; exit 1; }
        test ! -e "$tmp/bad.o"
    done
}
reject exceptions 'EXPORT int f() { throw 1; }'
reject exceptions 'EXPORT int f() { try { throw 1; } catch(int x) { return x; } }'
reject 'terminate handlers' $'#include <exception>\nvoid h() { __builtin_trap(); } EXPORT void f() { std::set_terminate(h); std::terminate(); }'
reject TLS 'thread_local volatile long x; EXPORT long f() { return x; }'
reject 'host threading' 'extern int __ftl_threaded; EXPORT int f() { return __ftl_threaded; }'
reject initializers 'EXPORT int f() { return 7; } int n = f();'
reject 'user imports' 'extern "C" int g() __attribute__((import_name("g"))); EXPORT int f() { return g(); }'
reject 'pointer results' 'EXPORT void* f() { return nullptr; }'
reject 'flat C signature' 'EXPORT int f(int (*p)()) { return p(); }'
reject 'function IDs' 'int h() { return 1; } EXPORT long f() { return reinterpret_cast<long>(&h); }'
reject 'function IDs' $'#include <bit>\nint h() { return 1; } EXPORT long f() { return std::bit_cast<long>(&h); }'
reject 'native function pointers' $'#include <bit>\nusing P = int(*)(); EXPORT int f(long n) { return std::bit_cast<P>(n)(); }'
reject 'function IDs' 'int h() { return 1; } EXPORT long f() { return __builtin_bit_cast(long, &h); }'
reject 'native function pointers' 'using P = int(*)(); EXPORT int f(long n) { return __builtin_bit_cast(P, n)(); }'
reject 'function IDs' $'#include <bit>\nstruct Ops { int (*p[1])(); }; int h() { return 1; } EXPORT long f() { Ops ops{{h}}; return std::bit_cast<long>(ops); }'
reject 'native function pointers' $'#include <bit>\nstruct Ops { int (*p)(); }; EXPORT int f(long n) { return std::bit_cast<Ops>(n).p(); }'
reject 'native function pointers' 'EXPORT int f(void* p) { return ((int(*)())p)(); }'
reject 'function IDs' 'int h() { return 1; } EXPORT long f() { auto p = &h; return reinterpret_cast<long&&>(p); }'
reject 'function IDs' 'int h() { return 1; } EXPORT long f() { return reinterpret_cast<long>(&static_cast<int(&)()>(h)); }'
reject 'native function pointers' 'using P = int(*)(); EXPORT int f(void* p) { return reinterpret_cast<P&>(p)(); }'
reject 'native function pointers' 'using P = int(*)(); EXPORT int f(long n) { return reinterpret_cast<P&&>(n)(); }'
reject 'native function pointers' 'using P = int(*)(); EXPORT int f(void* p) { return const_cast<P&>(p)(); }'
reject 'native function pointers' 'using P = int(*)(); EXPORT int f() { return static_cast<P&&>(0)(); }'
reject 'native function pointers' 'using F = int(); EXPORT int f(void* p) { return reinterpret_cast<F&&>(p)(); }'
reject 'compatible function references' 'int h() { return 1; } EXPORT int f() { auto p = &h; return reinterpret_cast<int(*&)(int)>(p)(1); }'
reject 'compatible function references' 'int h(int a) { return a; } EXPORT int f() { auto p = &h; return reinterpret_cast<int(&&)()>(*p)(); }'
reject 'virtual dispatch' 'struct A { virtual int g(){return 1;} }; EXPORT int f(void* p){return static_cast<A*>(p)->g();}'
reject 'atomic operation' $'#include <atomic>\nEXPORT int f(int* p) { return std::atomic_ref<int>(*p).fetch_add(1); }'
echo "Mach-O closed module tests passed"
