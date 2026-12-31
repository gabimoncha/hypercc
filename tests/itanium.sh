#!/usr/bin/env bash
# On x86-64 Linux, pass the Linux or an Android hypercc executable. Set
# QEMU_AARCH64 to run the arm64 peers.
set -euo pipefail
export LC_ALL=C
cc=$(realpath "${1:-build/hypercc}")
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export FTLC_CACHE_DIR="$tmp/cache"
target=$("$cc" -dumpmachine)
link=()
run=()
case "$target" in
    x86_64-linux-gnu) peer=${CLANGXX:-clang++} ;;
    x86_64-linux-android)
        peer=$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin/x86_64-linux-android29-clang++
        link=(-static "-Wl,--threads=1") ;;
    aarch64-linux-android)
        peer=$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android29-clang++
        link=(-static "-Wl,--threads=1")
        run=("${QEMU_AARCH64:-qemu-aarch64}") ;;
    *) echo "Expected an x86-64 Linux or Android compiler" >&2; exit 1 ;;
esac
if [[ $target == x86_64-* ]]; then
    machine='Advanced Micro Devices X86-64' call=R_X86_64_PLT32 address=R_X86_64_64
else
    machine=AArch64 call='R_AARCH64_(CALL|JUMP)26' address=R_AARCH64_ABS64
fi
native=("$cc" -j 1 --abi=itanium -c)
symbols() {
    nm -g "$1" | awk '$2 == "T" {print "T", $3} $1 == "U" && $2 ~ /^_ZNK?6bridge/ {print "U", $2}' | sort
}
cat > "$tmp/values.cpp" <<'EOF'
#include <limits>
struct Value { float number; int unit; };
struct Counter { float number; mutable int count; };
struct Named { const char *name; float number; };
constexpr float missing = std::numeric_limits<float>::quiet_NaN();
extern const Value zero, absent, automatic;
extern const Counter counter;
extern const Named relocated;
const Value zero = {0, 1};
const Value absent = {missing, 0};
const Value automatic = {missing, 3};
const Counter counter = {missing, 1};
const Named relocated = {"name", missing};
Value writable = {missing, 2};
EOF
for level in 0 3; do
    flags=(-std=c++23 -O"$level")
    # Folded aggregate initializers must retain const storage. Relocations
    # still need writable slots and mutable members can change after loading.
    "${native[@]}" "${flags[@]}" -fvisibility=hidden "$tmp/values.cpp" -o "$tmp/values.o"
    nm -g "$tmp/values.o" | awk '$3 ~ /^(zero|absent|automatic|counter|relocated|writable)$/ {print $2, $3}' \
        | sort > "$tmp/values"
    diff -u <(printf '%s\n' 'D counter' 'D relocated' 'D writable' 'R absent' 'R automatic' 'R zero') "$tmp/values"
    # No external toolchain on PATH during native object emission.
    PATH="$tmp" FTLC_VERIFY_IR=1 "$cc" -j 1 --abi=itanium -c "${flags[@]}" tests/itanium.cpp -o "$tmp/native.o"
    readelf -hWSr "$tmp/native.o" > "$tmp/elf"
    grep -Eq 'Type: +REL' "$tmp/elf"
    grep -Fq "$machine" "$tmp/elf"
    grep -Fq '.note.GNU-stack' "$tmp/elf"
    if grep -Fq '.ftlc.tu' "$tmp/elf"; then exit 1; fi
    grep -Eq "$call .*_ZN6bridge4HostC1Ei" "$tmp/elf"
    grep -Eq "$address .*_ZN6bridge4peerEi" "$tmp/elf"
    grep -Eq "$address .*_ZN6bridge5localEi" "$tmp/elf"
    # The reference object checks spelling only. Link the peer to hypercc's object.
    "$peer" "${flags[@]}" -c tests/itanium.cpp -o "$tmp/reference.o"
    diff -u <(symbols "$tmp/reference.o") <(symbols "$tmp/native.o")
    "$peer" "${flags[@]}" "${link[@]}" tests/itanium-peer.cpp "$tmp/native.o" -o "$tmp/peer"
    "${run[@]}" "$tmp/peer"
    echo "PASS $target O$level native symbols, methods, callbacks, virtual calls and layouts"

    "${native[@]}" "${flags[@]}" tests/itanium-names.cpp -o "$tmp/names.o"
    "$peer" "${flags[@]}" -c tests/itanium-names.cpp -o "$tmp/names-reference.o"
    diff -u <(symbols "$tmp/names-reference.o") <(symbols "$tmp/names.o")
    echo "PASS $target O$level $(symbols "$tmp/names.o" | wc -l) names match the platform compiler"

    PATH="$tmp" FTLC_VERIFY_IR=1 "${native[@]}" "${flags[@]}" tests/itanium-std.cpp -o "$tmp/std.o"
    "$peer" "${flags[@]}" -Wno-invalid-offsetof -c tests/itanium-std.cpp -o "$tmp/std-reference.o"
    diff -u <(symbols "$tmp/std-reference.o") <(symbols "$tmp/std.o")
    # The host supplies allocation and process state. Nothing private leaks.
    nm -u "$tmp/std.o" | awk '{print $2}' > "$tmp/imports"
    for symbol in _Znwm _ZdlPv _ZnwmSt11align_val_t _ZdlPvSt11align_val_t getenv atexit; do
        grep -Fxq "$symbol" "$tmp/imports" || { echo "missing import $symbol" >&2; exit 1; }
    done
    if grep -E '^(__ftl|mmap|brk)' "$tmp/imports"; then exit 1; fi
    "$peer" "${flags[@]}" -Wall -Wextra -Werror -Wno-invalid-offsetof -Wno-mismatched-new-delete -pthread "${link[@]}" \
        tests/itanium-std-peer.cpp "$tmp/std.o" -o "$tmp/std"
    "${run[@]}" "$tmp/std"
    echo "PASS $target O$level shared vectors, allocation, stack arguments, callbacks and threads"

    # Array cookies. Every hypercc and platform compiler pairing of the files
    # that call new[] and the files that call delete[].
    "$peer" "${flags[@]}" -Wno-mismatched-new-delete -c tests/itanium-array-main.cpp -o "$tmp/array.o"
    for part in itanium-array itanium-array-sized; do for half in MAKES DROPS; do
        PATH="$tmp" FTLC_VERIFY_IR=1 "${native[@]}" "${flags[@]}" "-D$half" "tests/$part.cpp" -o "$tmp/h-$half-$part.o"
        "$peer" "${flags[@]}" "-D$half" -c "tests/$part.cpp" -o "$tmp/c-$half-$part.o"
    done; done
    for a in h c; do for b in h c; do
        "$peer" "${link[@]}" "$tmp/array.o" "$tmp/$a"-MAKES-*.o "$tmp/$b"-DROPS-*.o -o "$tmp/array"
        "${run[@]}" "$tmp/array" || { echo "failed: array O$level $a$b" >&2; exit 1; }
    done; done
    echo "PASS $target O$level array new and delete in both directions"

    if [[ $target == *-android ]]; then
        "$peer" "${flags[@]}" -fPIC -Wno-invalid-offsetof -c tests/itanium-std-peer.cpp -o "$tmp/std-peer.o"
        # Without a definition for its host imports the DSO must fail to link.
        dso=("${peer/android29/android24}" -shared "-Wl,--no-undefined,-z,text,-z,max-page-size=16384" "$tmp/std.o" "$tmp/names.o" "$tmp/std-peer.o")
        "${dso[@]}" -o "$tmp/libstd.so"
        readelf -Wld "$tmp/libstd.so" > "$tmp/dso"
        if grep -Eq 'TEXTREL|GNU_STACK.*RWE' "$tmp/dso"; then exit 1; fi
        if "${dso[@]}" "$tmp/native.o" -o "$tmp/libbad.so" 2>"$tmp/error"; then exit 1; fi
        grep -Fq 'undefined symbol: bridge::Host::Host(int)' "$tmp/error"
        echo "PASS $target O$level position-independent API 24 shared library"
    fi
done

# Test the compiler's configured layout, independent of the test runner's environment.
printf '%s\n' '#if defined(__ANDROID__) && defined(__x86_64__) && __FTL_LIBCXX_LAYOUT == 1' \
    'int ndk_layout() { return 1; }' '#else' 'int private_layout() { return 1; }' '#endif' > "$tmp/layout.cpp"
"$cc" --abi=itanium -j 1 -c "$tmp/layout.cpp" -o "$tmp/layout.o"
ndk=0
if nm "$tmp/layout.o" | grep ndk_layout >/dev/null; then ndk=1; fi
reject() {
    printf '%s\n' "$1" > "$tmp/bad.cpp"
    if "$cc" -j 1 --abi=itanium -c "$tmp/bad.cpp" -o "$tmp/bad.o" 2>"$tmp/error"; then
        echo "unexpected success: $1" >&2
        exit 1
    fi
    grep -Fq -- "$2" "$tmp/error" || { cat "$tmp/error"; exit 1; }
}
if (( !ndk )); then
    reject 'struct S { int n; }; int f(S s) { return s.n; }' 'fixed scalar'
    reject 'struct S { int n; }; S f() { return S{0}; }' 'fixed scalar'
else
    tok='struct Tok { int v; explicit Tok(int); Tok(const Tok&) = delete; };'
    reject "$tok int f(Tok t) { return t.v; }" 'trivial for calls'
    reject "$tok Tok f() { return Tok(3); }" 'trivial for calls'
    printf '%s\n' 'struct Movable { int v; Movable(const Movable&) = delete; Movable(Movable&&) = default; };' \
        'int read(Movable t) { return t.v; }' > "$tmp/movable.cpp"
    "${native[@]}" -std=c++20 "$tmp/movable.cpp" -o "$tmp/movable.o"
fi
reject 'struct S { long n, m; }; int f(S s) { return s.n; }' 'fixed scalar'
reject 'struct S { int n; ~S(); }; S f() { return S{0}; }' 'fixed scalar'
reject 'struct S { int n; }; int f(S, ...) { return 1; }' 'fixed scalar'
reject 'int f(int, ...) { return 0; }' 'fixed scalar'
reject 'int f(int,int,int,int,int,int,int,int,short) { return 0; }' 'register arguments'
reject 'int next(); int n = next(); int f() { return n; }' 'dynamic global'
reject 'struct S { float x; }; float next(); extern const S s = {next()};' 'dynamic global'
reject 'thread_local int n; int f() { return ++n; }' 'TLS'
reject 'int f() { throw 1; }' 'does not support exceptions'
reject 'struct X {int n;}; int f(int X::*) {return 1;}' 'fixed scalar'
# Storage is checked through records, elements, callbacks and interfaces.
layout='incompatible standard library'
if (( !ndk )); then
    reject $'#include <string>\nint f(const std::string& s) { return int(s.size()); }' "$layout"
    reject $'#include <string>\nstruct S { int n; std::string s; }; int f(S& s) { return s.n; }' "$layout"
    reject $'#include <string>\nstruct S { std::string* s; }; int f(S& s) { return int(s.s->size()); }' "$layout"
    reject $'#include <string>\n#include <vector>\nint f(std::vector<std::string>& s) { return int(s.size()); }' "$layout"
    reject $'#include <string>\nint f(int (*g)(const std::string&)) { return g("x"); }' "$layout"
    reject $'#include <string>\nstruct S { virtual int g(const std::string&) = 0; }; int f(S& s) { return s.g("x"); }' "$layout"
fi
reject $'#include <map>\nstruct S { std::map<int, int> m; int g(); }; int S::g() { return m[1]; }' "$layout"
reject $'#include <map>\nint f(std::map<int, int>& m) { return m[1]; }' "$layout"
if (( !ndk )); then
    reject $'#include <vector>\nint f(std::vector<bool>& v) { return int(v.size()); }' "$layout"
fi
reject $'#include <optional>\nint f(std::optional<int>& v) { return *v; }' "$layout"
reject $'#include <span>\nint f(std::span<int, 4>& v) { return v[0]; }' "$layout"
reject $'#include <mutex>\nvoid f(std::mutex& m) { m.lock(); }' "$layout"
reject $'#include <functional>\nint f(std::function<int()>& g) { return g(); }' "$layout"
reject $'#include <cstdio>\nint f(FILE* p) { return fputc(65, p); }' "$layout"
reject $'#include <unistd.h>\nextern char** environ; char* f() { return environ[0]; }' "'environ'"
if [[ $target == *-android ]]; then reject 'int f(long double* p) { return *p > 1; }' 'long double'; fi
# Both sides define these variables, but only the platform compiler exports them.
shared='cannot share the variable'
reject 'inline int n; int f() { return n; }' "$shared"
reject 'struct S { static inline int n = 2; }; int f() { return S::n++; }' "$shared"
reject 'inline int g() { static int n; return ++n; } int f() { return g(); }' "$shared"
reject 'template <class T> T& g() { static T n; return n; } int f() { return ++g<int>(); }' "$shared"
reject 'template<class T> T slot; int f() { return ++slot<int>; }' "$shared"
reject 'template<class T> struct S { static int n; }; template<class T> int S<T>::n; int f() { return ++S<int>::n; }' "$shared"
reject 'inline int g() { return []{ static int n; return ++n; }(); } int f() { return g(); }' "$shared"
reject $'#include <memory>\nstruct R { int n; }; inline int g() { static const auto r = std::make_shared<R>(); return ++r->n; } int f() { return g(); }' "$shared"
reject 'int next(); inline int g() { static const int n = next(); return n; } int f() { return g(); }' "$shared"
reject 'struct R { int n; R(): n(42) {} }; inline int g() { static const R r{}; return r.n; } int f() { return g(); }' "$shared"
# The same types are fine in private code, including behind a function pointer.
printf '%s\n' '#include <map>' '#include <string>' \
    'namespace { struct S { std::map<int, std::string> m; size_t g(int n) { m[n] = "ab"; return m[n].size(); } }; }' \
    'static size_t size(const std::string& s) { return s.size(); }' \
    'struct Handle { struct Impl; Impl* p; size_t get() const; }; struct Handle::Impl { std::string s; };' \
    'size_t Handle::get() const { return p->s.size(); }' \
    'inline int unused() { static int n; return ++n; }' 'inline const int two = 2;' \
    'template<class T> static T local; int bump() { return []{ static int n; return ++n + ++local<int>; }(); }' \
    'struct A { int i = 3; }; inline int constant() { static const A a{}; return a.i; }' \
    'namespace { inline int once() { static int n; return ++n; } }' \
    'int main() { S s; if (once() != 1 || once() != two || bump() != 2 || constant() != 3) return 1; size_t (*p)(const std::string&) = size; Handle::Impl i{"abc"}; return s.g(3) + p("abcd") + Handle{&i}.get() != 9; }' > "$tmp/private.cpp"
for level in 0 3; do
    "${native[@]}" -O"$level" "$tmp/private.cpp" -o "$tmp/private.o"
    "$peer" "${link[@]}" "$tmp/private.o" -o "$tmp/private"
    "${run[@]}" "$tmp/private"
done
if "$cc" -j 1 --abi=itanium tests/itanium.cpp -o "$tmp/invalid" 2>"$tmp/error"; then exit 1; fi
grep -Fq 'requires uninstrumented -c' "$tmp/error"
(
    cd "$tmp"
    echo 'int add(int i) { return i+1; }' >one.cpp
    echo 'int add(int); int main() { return add(4)!=5; }' >two.cpp
    "$cc" -j 1 --abi=itanium -c -MD one.cpp two.cpp
    test -s one.d && test -s two.d
    "$peer" "${link[@]}" one.o two.o -o two
    "${run[@]}" ./two
)
if [[ $target == x86_64-linux-gnu ]]; then
    "$cc" -j 1 -c tests/itanium.cpp -o "$tmp/wrapper.o"
    readelf -WS "$tmp/wrapper.o" > "$tmp/sections"
    grep -Fq '.ftlc.tu' "$tmp/sections"
fi
