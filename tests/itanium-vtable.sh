#!/usr/bin/env bash
# On x86-64 Linux, pass the Linux or an Android hypercc executable. Set
# QEMU_AARCH64 to run the arm64 peers.
# Native classes, vtables, type information and ownership in both directions.
set -euo pipefail
export LC_ALL=C
cc=$(realpath "${1:-build/hypercc}")
tests=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export FTLC_CACHE_DIR="$tmp/cache"
target=$("$cc" -dumpmachine)
link=(-pthread)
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
address=R_X86_64_64
if [[ $target == aarch64-* ]]; then address=R_AARCH64_ABS64; fi
native() { FTLC_VERIFY_IR=1 "$cc" -j 1 --abi=itanium -std=c++23 "$@"; }

# Every word of each vtable and type_info, with aliases of one address merged.
tables() {
    readelf -WS "$1" | sed -nE 's/^ *\[ *([0-9]+)\] (\.[^ ]+) .*/\1 \2/p' > "$tmp/sections"
    { sed 's/^/S /' "$tmp/sections"; readelf -Ws "$1" | sed 's/^/Y /'; readelf -Wr "$1" | sed 's/^/R /'; } | awk -v address="$address" '
        function value(s,  i, r) {
            for (i = 1; i <= length(s); i++) r = r * 16 + index("0123456789abcdef", substr(s, i, 1)) - 1
            return r
        }
        $1 == "S" { section[$3] = $2 }
        $1 == "Y" && $2 ~ /^[0-9]+:$/ && $9 ~ /^_ZT[VI]N2vt/ && $6 != "LOCAL" {
            n++; name[n] = $9; at[n] = $3; size[n] = $4; bind[n] = $6; where[n] = $8 }
        $1 == "R" && $2 == "Relocation" { split($4, p, "\x27"); s = p[2]; sub(/^\.rela/, "", s); current = section[s] }
        $1 == "R" && $4 == address { to = $6 " " $7 $8; sub(/D2Ev/, "D1Ev", to); word[current, value($2)] = to }
        END { for (i = 1; i <= n; i++) {
            print name[i], bind[i], size[i]
            if (where[i] != "UND") for (o = 0; o < size[i]; o += 8)
                print name[i], o, word[where[i], value(at[i]) + o] } }' | sort
}
one() {
    local level=$1 dir="$tmp/$1"
    mkdir "$dir"
    # No external toolchain on PATH during native object emission.
    PATH="$dir" native -O"$level" -c "$tests/itanium-vtable.cpp" -o "$dir/native.o"
    "$peer" -std=c++23 -O"$level" -c "$tests/itanium-vtable-peer.cpp" -o "$dir/peer.o"
    # Weak definitions exist in both objects. Either one can win.
    "$peer" "${link[@]}" "$dir/peer.o" "$dir/native.o" -o "$dir/first"
    "${run[@]}" "$dir/first"
    "$peer" "${link[@]}" "$dir/native.o" "$dir/peer.o" -o "$dir/last"
    "${run[@]}" "$dir/last"
    "$peer" -shared -Wl,-z,text -Wl,-z,relro -Wl,-z,now "$dir/native.o" -o "$dir/libnative.so"
    if [[ $target == x86_64-linux-gnu ]]; then
        "$peer" "$dir/peer.o" "$dir/libnative.so" -rdynamic -Wl,-rpath,"$dir" -o "$dir/shared"
        "$dir/shared"
    fi
    nm -u "$dir/native.o" > "$dir/imports"
    for symbol in _ZnwmSt11align_val_t _Znwm _ZdlPv __dynamic_cast __cxa_pure_virtual _ZTIi \
                  _ZTIN2vt4HostE _ZTVN10__cxxabiv120__si_class_type_infoE; do
        grep -Eq " $symbol\$" "$dir/imports" || { echo "missing import $symbol" >&2; return 1; }
    done

    # Two objects share a header with implicitly inline members. A caller in
    # another object can pass values that main never does.
    native -O"$level" -c "$tests/itanium-closed.cpp" -o "$dir/closed.o"
    native -O"$level" -DSECOND -c "$tests/itanium-closed.cpp" -o "$dir/second.o"
    "$peer" "${link[@]}" -std=c++23 -DPEER "$tests/itanium-closed.cpp" "$dir/closed.o" "$dir/second.o" -o "$dir/closed"
    timeout 60 "${run[@]}" "$dir/closed" # a lost wakeup must not hang the suite
    echo "PASS $target O$level vtables, type information, ownership, link orders and host threads"
}
one 0 & first=$!
one 3 & second=$!
failed=0
wait "$first" || failed=1
wait "$second" || failed=1
((failed == 0))

# Slot order and linkage must match the peer's own output for the same source.
"$peer" -std=c++23 -O0 -fno-exceptions -c "$tests/itanium-vtable.cpp" -o "$tmp/reference.o"
tables "$tmp/reference.o" | grep -v GLOBAL__N_1 | grep -v 4Cell > "$tmp/expected"
tables "$tmp/0/native.o" | grep -v 4Cell > "$tmp/actual"
test "$(wc -l < "$tmp/expected")" -gt 60
diff -u "$tmp/expected" "$tmp/actual"
echo "PASS $target vtable words and linkage equal to Clang++"

# Test the compiler's configured layout, independent of the test runner's environment.
printf '%s\n' '#if defined(__ANDROID__) && defined(__x86_64__) && __FTL_LIBCXX_LAYOUT == 1' \
    'int ndk_layout() { return 1; }' '#else' 'int private_layout() { return 1; }' '#endif' > "$tmp/layout.cpp"
"$cc" --abi=itanium -j 1 -c "$tmp/layout.cpp" -o "$tmp/layout.o"
ndk=0
if nm "$tmp/layout.o" | grep ndk_layout >/dev/null; then ndk=1; fi
reject() {
    printf '%s\n' "$1" > "$tmp/bad.cpp"
    if native -c "$tmp/bad.cpp" -o "$tmp/bad.o" 2>"$tmp/error"; then
        echo "unexpected success: $1" >&2
        exit 1
    fi
    grep -Fq -- "$2" "$tmp/error" || { cat "$tmp/error"; exit 1; }
}
base='struct A { virtual ~A(); int a; }; struct B { virtual ~B(); int b; }; '
reject "$base struct C : A, B {}; int f() { C c; return c.a; }" 'multiple inheritance'
reject "$base struct C : virtual A {}; int f() { C c; return c.a; }" 'virtual inheritance'
reject "$base struct C : private A {}; int f() { C c; return 0; }" 'non-public inheritance'
reject 'struct A { int n; }; struct C : A { virtual ~C(); }; C::~C() {}' 'non-polymorphic base'
reject $'#include <exception>\nstruct E : std::exception {}; int f() { E e; return 0; }' 'standard library class'
if (( !ndk )); then
    reject $'#include <string>\nstruct E { virtual ~E(); std::string s; }; E::~E() {}' 'standard library layout'
    reject $'#include <memory>\nstruct E { virtual ~E(); std::shared_ptr<int> s; }; E::~E() {}' 'standard library layout'
fi
reject $'#include <map>\nstruct E { virtual ~E(); std::map<int,int> s; }; E::~E() {}' 'standard library layout'
reject 'struct E { virtual ~E(); int E::* p; }; E::~E() {}' 'pointer to member'
reject 'struct P { long a, b, c; }; struct E { virtual P g(); }; P E::g() { return {}; }' 'fixed scalar'
reject "$base struct Z : B, A {}; struct X { virtual A* g(); }; struct Y : X { Z* g() override; }; Z* Y::g() { return 0; }" 'covariant'
reject "$base struct C : A {}; int f(A& a) { return dynamic_cast<C&>(a).a; }" 'which can throw'
reject $'#include <typeinfo>\nconst std::type_info& f() { return typeid(int*); }' 'type information'
reject 'inline int g() { struct L { virtual int f() { return 1; } } l; L& r = l; return r.f(); } int f() { return g(); }' 'inline function'
reject $'#include <new>\nint* f() { return new (std::nothrow) int; }' 'nothrow'
reject $'#include <new>\nvoid* f() { return ::operator new(4, std::nothrow); }' 'nothrow'
if (( !ndk )); then
    reject $'#include <string>\nstruct E { virtual ~E(); virtual int g(const std::string&); }; E::~E() {}' 'standard library layout'
    reject $'#include <string>\nstruct E { virtual int g(const std::string&); }; int f(E& e) { return e.g("x"); }' 'standard library layout'
fi
reject '#pragma pack(1)
struct A { virtual int f(); char c; int n; }; int A::f() { return n; }' 'packed'
reject "$base A object;" 'dynamic global'
echo "PASS $target unsupported classes are rejected"
