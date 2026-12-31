#!/usr/bin/env bash
# Apple silicon macOS or x86-64 Linux (host or static Android Bionic).
set -euo pipefail
ulimit -c 0
hc=$(cd "$(dirname "${1:?pass hypercc}")" && pwd)/$(basename "$1")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
mkdir empty
export FTLC_VERIFY_IR=1 FTLC_NOCACHE=1
target=$("$hc" -dumpmachine)
peer=("${CLANGXX:-clang++}")
link=(-fexceptions)
extra=()
languages=(cpp)
case "$target" in
    arm64-apple-darwin)
        languages+=(mm)
        extra=(-stdlib=libc++ -isysroot "$(xcrun --sdk macosx --show-sdk-path)") ;;
    x86_64-linux-android)
        peer=("$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin/x86_64-linux-android29-clang++")
        link+=(-static "-Wl,--threads=1")
        extra=(--require-sysv-va-list) ;;
    x86_64-linux-gnu) extra=(--require-sysv-va-list) ;;
    *) echo "Unsupported target $target" >&2; exit 1 ;;
esac
cat > api.h <<'CPP'
#include <stdarg.h>
struct Layout {
    float data[2];
    float margin(unsigned i) const { return data[i]; }
};
struct Base { virtual int depth() const = 0; };
struct Opaque;
Opaque* relay(Opaque*);
Opaque* identity(Opaque&);
float readMargin(const Layout&, unsigned);
int depth(Base*);
using Logger = int (*)(const char*, va_list);
int forwardLog(Logger, const char*, va_list);
int invokeLog(Logger, const char*, ...);
int localLog(Logger);
int peerLog(const char*, ...);
int callPeerLog();
int unwind(int (*)(int), int);
int stopAtBoundary(int (*)(int)) noexcept;
void raiseNumber(int);
#ifdef __APPLE__
extern int drops;
int cleanup(int (*)(int));
int handle(int (*)(int));
void raiseLogic(const char*);
void raiseLength(const char*);
void raiseArray();
#endif
CPP
cat > unit.cpp <<'CPP'
#include "api.h"
#if !defined(__cpp_exceptions) || !defined(__EXCEPTIONS)
#error missing C++ exception features
#endif
struct Unsupported {};
inline void unusedThrow() { throw Unsupported{}; }
#ifndef __APPLE__
#include <map>
void unusedFunction(std::map<int, int>&);
struct Declarations { void unusedMethod(std::map<int, int>&); };
#endif
Opaque* relay(Opaque* p) { return identity(*p); }
template<auto Get> static float read(const Layout& l, unsigned edge) {
    return (l.*Get)(edge);
}
float readMargin(const Layout& l, unsigned edge) { return read<&Layout::margin>(l, edge); }
int depth(Base* p) { return (p->*(&Base::depth))(); }
#if defined(__x86_64__)
static_assert(sizeof(va_list) == 24);
static_assert(sizeof(__builtin_va_list) == 24);
#endif
int forwardLog(Logger logger, const char* fmt, va_list args) {
    va_list copy;
    va_copy(copy, args);
    for (int i = 1; i <= 10; ++i) {
        int n = va_arg(copy, int);
        double d = va_arg(copy, double);
        if (n != i || d != i + 0.25) return -1;
    }
    va_end(copy);
    return logger(fmt, args);
}
int invokeLog(Logger logger, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int result = forwardLog(logger, fmt, args);
    va_end(args);
    return result;
}
int localLog(Logger logger) {
    return invokeLog(logger, "x", 1, 1.25, 2, 2.25, 3, 3.25, 4, 4.25, 5, 5.25,
                 6, 6.25, 7, 7.25, 8, 8.25, 9, 9.25, 10, 10.25);
}
int callPeerLog() {
    return peerLog("x", 1, 1.25, 2, 2.25, 3, 3.25, 4, 4.25, 5, 5.25, 6, 6.25, 7, 7.25);
}
__attribute__((noinline)) int unwind(int (*fn)(int), int v) {
    volatile int slots[8];
    slots[3] = 2;
    return fn(v) + slots[3];
}
void raiseNumber(int n) { throw n + 1; }
static int pass(int (*fn)(int)) { return fn(61); }
int stopAtBoundary(int (*fn)(int)) noexcept { return pass(fn); }
#ifdef __APPLE__
#include <stdexcept>
#include <variant>
#include <new>
void raiseLogic(const char* msg) { throw std::logic_error(msg); }
void raiseLength(const char* msg) { throw std::length_error(msg); }
void raiseArray() { throw std::bad_array_new_length(); }
struct Guard { ~Guard() { ++drops; } };
int cleanup(int (*fn)(int)) { Guard guard; return fn(41); }
int handle(int (*fn)(int)) {
    try { Guard guard; return fn(42); }
    catch (...) { return drops; }
}
#endif
CPP
cp unit.cpp unit.mm
cat > peer.cpp <<'CPP'
#include "api.h"
#include <cassert>
#include <exception>
#include <cstdlib>
#ifdef __APPLE__
#include <stdexcept>
#include <cstring>
#include <new>
#endif
struct Derived : Base { int depth() const override { return 73; } };
struct Opaque { int value; };
Opaque* identity(Opaque& x) { ++x.value; return &x; }
int drops;
int peerLog(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    for (int i = 1; i <= 7; ++i) {
        assert(va_arg(args, int) == i);
        assert(va_arg(args, double) == i + 0.25);
    }
    va_end(args);
    return *fmt;
}
static int logger(const char* fmt, va_list args) {
    assert(*fmt == 'x');
    for (int i = 1; i <= 10; ++i) {
        assert(va_arg(args, int) == i);
        assert(va_arg(args, double) == i + 0.25);
    }
    return 17;
}
static int start(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int n = forwardLog(logger, fmt, args);
    va_end(args);
    return n;
}
static int remote(int n) { if (n) throw n; return 5; }
int main(int argc, char**) {
    if (argc > 1) {
        std::set_terminate([] {
            auto e = std::current_exception();
            if (!e) std::_Exit(69);
            try { std::rethrow_exception(e); }
            catch (int n) { std::_Exit(n == 61 ? 73 : 70); }
            catch (...) { std::_Exit(71); }
        });
        // Keep a real outer handler. A lost noexcept boundary would let
        // the exception escape to this catch instead of terminating.
        int (*volatile invoke)(int (*)(int)) = stopAtBoundary;
        try { return invoke(remote); } catch (...) { return 72; }
    }
    Derived d;
    Opaque token{42};
    assert(relay(&token) == &token && token.value == 43);
    assert(depth(&d) == 73);
    Layout l{{-5.25f, 27.5f}};
    assert(readMargin(l, 0) == -5.25f && readMargin(l, 1) == 27.5f);
    assert(start("x", 1, 1.25, 2, 2.25, 3, 3.25, 4, 4.25, 5, 5.25,
                 6, 6.25, 7, 7.25, 8, 8.25, 9, 9.25, 10, 10.25) == 17);
    assert(localLog(logger) == 17);
    assert(callPeerLog() == 'x');
    assert(invokeLog(logger, "x", 1, 1.25, 2, 2.25, 3, 3.25, 4, 4.25, 5, 5.25,
                     6, 6.25, 7, 7.25, 8, 8.25, 9, 9.25, 10, 10.25) == 17);
    assert(unwind(remote, 0) == 7);
    assert(stopAtBoundary([](int v) { return v + 1; }) == 62);
    try { unwind(remote, 39); return 1; } catch (int n) { assert(n == 39); }
    try { raiseNumber(39); return 2; } catch (int n) { assert(n == 40); }
#ifdef __APPLE__
    try { cleanup(remote); return 3; } catch (int n) { assert(n == 41 && drops == 1); }
    assert(handle(remote) == 2 && drops == 2);
    try { raiseLogic("logic"); return 4; }
    catch (const std::logic_error& e) { assert(!std::strcmp(e.what(), "logic")); }
    try { raiseLength("length"); return 5; }
    catch (const std::length_error& e) { assert(!std::strcmp(e.what(), "length")); }
    try { raiseArray(); return 6; } catch (const std::bad_array_new_length&) {}
#endif
}
CPP
native() {
    PATH="$work/empty" "$hc" -j1 --abi=itanium -c -std=c++20 -fexceptions "${extra[@]}" "$@"
}
reject() {
    printf '%s\n' "$2" > bad.cpp
    if native bad.cpp -o bad.o >log 2>&1; then echo "accepted $2" >&2; exit 1; fi
    grep -Fq "$1" log || { cat log; exit 1; }
    test ! -f bad.o
}
reject 'pointers to member functions' 'struct S { int f(); }; int call(S& s, int (S::*p)()) { return (s.*p)(); }'
reject 'fundamental arithmetic' 'struct S {}; void f() { throw S{}; }'
reject 'fundamental arithmetic' 'struct S {}; inline void g() { throw S{}; } void f() { g(); }'
cat > throwing.cpp <<'CPP'
int foreign(int);
struct Td { ~Td() noexcept(false) { foreign(9); } };
int f(int v) { Td t; return foreign(v); }
CPP
cp throwing.cpp throwing.mm
for lang in "${languages[@]}"; do
    for opt in -O0 -O3; do
        if native "$opt" "throwing.$lang" -o throwing.o >log 2>&1; then
            echo "accepted a second exception during $lang cleanup" >&2
            exit 1
        fi
        grep -Fq 'C++ cleanup' log || { cat log; exit 1; }
        test ! -f throwing.o
    done
done
if [[ $target != x86_64-linux-gnu ]]; then
    cat > cleanup.c <<'C'
extern int foreign(int);
void drop(int* p) { *p = 0; }
int probe(int v) {
    int x __attribute__((cleanup(drop))) = v;
    return foreign(x);
}
C
    cflags=(--emit-macho=arm64-macos --export-all-c)
    if [[ $target == x86_64-linux-android ]]; then
        cflags=(--android-object --android-c-runtime --export-all-c)
    fi
    reject_native_c() {
        if "$hc" -j1 "${cflags[@]}" "$@" cleanup.c -o c-cleanup.o >log 2>&1; then
            echo "accepted $* with unsupported native C cleanup" >&2
            exit 1
        fi
        grep -Fq 'unsupported for native C input' log || { cat log; exit 1; }
        test ! -f c-cleanup.o
    }
    reject_native_c -fexceptions
    reject_native_c -funwind-tables -fcxx-exceptions
    "$hc" -j1 "${cflags[@]}" -fexceptions -fno-exceptions -funwind-tables cleanup.c -o c-cleanup.o
fi
if [[ $target == x86_64-* ]]; then
    reject 'incompatible standard library' $'#include <map>\nvoid use(std::map<int,int>&); void f(void* p) { use(*static_cast<std::map<int,int>*>(p)); }'
    reject 'incompatible standard library' $'#include <map>\nvoid use(std::map<int,int>&); bool f() { auto p = &use; return p != nullptr; }'
    reject 'incompatible standard library' $'#include <map>\nstruct H; void f(H*); struct H { std::map<int,int> m; }; void f(H*) {}'
    reject 'incompatible standard library' $'#include <map>\nstruct V { virtual void use(std::map<int,int>&); }; void f(V*) {}'
    reject 'ELF catch' 'void peer(); void f() { try { peer(); } catch (...) {} }'
    reject 'C++ cleanup' 'struct S { ~S() noexcept(false); }; void peer(); void f() { S s; peer(); }'
fi
cat > cleanup.cpp <<'CPP'
int foreign(int);
void record(int) noexcept;
struct Guard { ~Guard() { record(1); } };
struct Member { ~Member() { record(2); } };
struct Parent : Guard {
    Member member;
    int last;
    explicit Parent(int v) : last(foreign(v)) {}
    ~Parent() { record(3); }
};
struct Payload {
    char storage[19037];
    explicit Payload(int v) { storage[0] = char(v); }
};
static inline int inner(int v) { Guard g; return foreign(v); }
int direct(int v) { Guard g; return foreign(v); }
int discard(int v) { Guard g; foreign(v); return 42; }
int nested(int v) { Member outer; return inner(v); }
int temporary(int v) { return (Guard{}, foreign(v)); }
int construct(int v) { Parent p(v); return p.last; }
int allocate(int v) {
    Payload* p = new Payload(foreign(v));
    int n = p->storage[0];
    delete p;
    return n;
}
int guarded(int v) { static int n = foreign(v); return n; }
CPP
cat > cleanup-peer.cpp <<'CPP'
#include <cassert>
#include <cstdlib>
#include <new>
int direct(int), discard(int), nested(int), temporary(int), construct(int), allocate(int), guarded(int);
static int drops, allocated, freed, calls;
static void* watched;
void* operator new(__SIZE_TYPE__ n) {
    void* p = std::malloc(n);
    if (!p) throw std::bad_alloc();
    if (n == 19037) { ++allocated; watched = p; }
    return p;
}
void operator delete(void* p) noexcept {
    if (p && p == watched) { ++freed; watched = nullptr; }
    std::free(p);
}
void record(int v) noexcept { drops = drops * 10 + v; }
int foreign(int v) { ++calls; if (v > 0) throw v; return -v; }
static void check(int (*fn)(int), int expected) {
    drops = 0;
    try { fn(37); std::abort(); }
    catch (int n) { assert(n == 37 && drops == expected); }
}
int main() {
    check(direct, 1);
    // A discarded, nonzero return register is not an unwind object.
    assert(discard(-73) == 42 && drops == 11);
    check(discard, 1);
    check(nested, 12);
    check(temporary, 1);
    check(construct, 21);
    assert(construct(-7) == 7 && drops == 21321);
    check(allocate, 0);
    assert(allocated == 1 && freed == 1);
    assert(allocate(-8) == 8 && allocated == 2 && freed == 2);
    calls = 0;
    check(guarded, 0);
    assert(guarded(-9) == 9 && guarded(10) == 9 && calls == 2);
}
CPP
cat > opt-out.cpp <<'CPP'
#if defined(__cpp_exceptions) || defined(__EXCEPTIONS)
#error C++ exceptions were explicitly disabled
#endif
struct Guard { ~Guard(); };
int foreign(int);
int noCleanup() { Guard g; return foreign(1); }
CPP
native -fno-exceptions -funwind-tables opt-out.cpp -o opt-out.o
if nm -u opt-out.o | grep -E '_Unwind_Resume|__gxx_personality'; then exit 1; fi
if native -fno-unwind-tables cleanup.cpp -o conflict.o >log 2>&1; then
    echo "accepted -fexceptions without native unwind tables" >&2
    exit 1
fi
grep -Fq 'requires native unwind tables' log
test ! -f conflict.o
for opt in -O0 -O3; do
    "${peer[@]}" -std=c++20 "$opt" -fexceptions -c cleanup-peer.cpp -o cleanup-peer.o
    for mode in default -funwind-tables -fexceptions; do
        flags=()
        if [[ $mode != default ]]; then flags+=("$mode"); fi
        PATH="$work/empty" "$hc" -j1 --abi=itanium -c -std=c++20 "$opt" ${flags[@]+"${flags[@]}"} cleanup.cpp -o cleanup.o
        if [[ $target == x86_64-* ]]; then
            readelf -Wrs cleanup.o > cleanup-relocs
            for name in __cxa_guard_abort __cxa_guard_release __cxa_guard_acquire _Unwind_Resume _ZdlPv; do
                grep -q "$name" cleanup-relocs
            done
        fi
        "${peer[@]}" cleanup-peer.o cleanup.o "${link[@]}" -o cleanup
        ./cleanup
        echo "PASS $target $opt $mode peer cleanup, partial construction, new and guard retry"
    done
done
if [[ $target == x86_64-linux-android ]]; then
    cat > ndk.cpp <<'CPP'
#if __FTL_LIBCXX_LAYOUT == 1
#include <stdexcept>
#include <vector>
#include <new>
void raiseLogic(const char* msg) { throw std::logic_error(msg); }
void raiseArray() { throw std::bad_array_new_length(); }
void raiseAlloc() { throw std::bad_alloc(); }
void assignPointers(std::vector<int*>& dst, const std::vector<int*>& src) {
    dst = src;
}
void insertPointer(std::vector<int*>& dst, int* value) {
    dst.insert(dst.begin(), value);
}
int resize(unsigned long n) {
    std::vector<int> v;
    v.resize(n);
    v.shrink_to_fit();
    int x = v.at(1);
    v.clear();
    v.shrink_to_fit();
    return x + int(v.capacity());
}
#else
void privateLayout() {}
#endif
CPP
    cat > ndk-peer.cpp <<'CPP'
#include <cassert>
#include <cstring>
#include <new>
#include <stdexcept>
#include <vector>
void raiseLogic(const char*);
void raiseArray();
void raiseAlloc();
void assignPointers(std::vector<int*>&, const std::vector<int*>&);
void insertPointer(std::vector<int*>&, int*);
int resize(unsigned long);
int main() {
    int a = 1, b = 2;
    std::vector<int*> dst, src{&a, nullptr, &b};
    assignPointers(dst, src);
    assert(dst == src);
    int** storage = dst.data();
    src = {&b};
    assignPointers(dst, src);
    assert(dst == src && dst.data() == storage);
    assignPointers(dst, dst);
    assert(dst == src);
    assignPointers(dst, {});
    assert(dst.empty());
    std::vector<int*> inserted;
    insertPointer(inserted, &a);
    insertPointer(inserted, &b);
    assert(inserted.size() == 2 && inserted[0] == &b && inserted[1] == &a);
    static_assert(sizeof(std::logic_error) == 16 && sizeof(std::length_error) == 16);
    static_assert(sizeof(std::out_of_range) == 16 && sizeof(std::bad_alloc) == 8);
    static_assert(sizeof(std::bad_array_new_length) == 8);
    try { raiseLogic("native"); return 1; }
    catch (const std::logic_error& e) { assert(!std::strcmp(e.what(), "native")); }
    try { raiseArray(); return 2; } catch (const std::bad_array_new_length&) {}
    try { raiseAlloc(); return 3; } catch (const std::bad_alloc&) {}
    assert(resize(3) == 0);
    try { resize(1); return 4; } catch (const std::out_of_range&) {}
    try { resize(~0UL); return 5; } catch (const std::length_error&) {}
}
CPP
    for opt in -O0 -O3; do
        native "$opt" ndk.cpp -o ndk.o
        if nm ndk.o | grep privateLayout >/dev/null; then break; fi
        "${peer[@]}" -std=c++20 "$opt" ndk-peer.cpp ndk.o "${link[@]}" -o ndk
        ./ndk
        echo "PASS $target $opt NDK allocator and vector exceptions"
    done
fi
for lang in "${languages[@]}"; do
    libs=("${link[@]}")
    if [[ $lang == mm ]]; then libs+=(-lobjc); fi
    for opt in -O0 -O3; do
        native "$opt" "unit.$lang" -o unit.o
        if [[ $target == x86_64-* ]]; then
            readelf -Wrs unit.o > relocs
            grep -q '__gxx_personality_v0' relocs
            grep -q '__cxa_begin_catch' relocs
            grep -q '_ZSt9terminatev' relocs
            grep -q '\.gcc_except_table' relocs
            readelf -wf unit.o > frames
            grep -q 'zPLR' frames
        fi
        "${peer[@]}" -std=c++20 "$opt" peer.cpp unit.o "${libs[@]}" -o run
        ./run
        rc=0
        ./run terminate || rc=$?
        [[ $rc == 73 ]] || { echo "noexcept handler exited $rc" >&2; exit 1; }
        echo "PASS $target $lang $opt member calls, logger and native exceptions"
    done
done
