#!/bin/bash
# Apple silicon macOS with Xcode. Nothing here starts a Simulator or a device.
# usage: bash tests/macho-itanium.sh /path/to/hypercc [LEVELS] [PARTS]
# LEVELS is "0 3" and PARTS "pairs library ios options" by default. The parts
# are independent, so separate invocations can run side by side.
set -euo pipefail
cc=${1:?usage: bash tests/macho-itanium.sh /path/to/hypercc [LEVELS] [PARTS]}
levels=${2:-"0 3"}
parts=${3:-"pairs library ios options"}
src=$(cd "$(dirname "$0")" && pwd)/macho-itanium
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export FTLC_VERIFY_IR=1 FTLC_NOCACHE=1
sdk=$(xcrun --sdk macosx --show-sdk-path)
clang=(xcrun --sdk macosx clang++ -arch arm64 -std=c++20 -Wno-dynamic-class-memaccess)
native() { "$cc" --abi=itanium -c -std=c++20 -stdlib=libc++ -isysroot "$sdk" "$@"; }

# Each program has two halves and a Clang main. Build every pairing.
pairs() {
    local name=$1 split=$2 a b
    native "-O$level" "$src/$name.cpp" -o "$tmp/h0.o"
    native "-O$level" "-D$split" "$src/$name.cpp" -o "$tmp/h1.o"
    "${clang[@]}" "-O$level" -c "$src/$name.cpp" -o "$tmp/c0.o"
    "${clang[@]}" "-O$level" "-D$split" -c "$src/$name.cpp" -o "$tmp/c1.o"
    "${clang[@]}" "-O$level" -c "$src/$name-main.cpp" -o "$tmp/main.o"
    for half in 0 1; do
        # Strong external definitions Clang emits. A complete constructor of an
        # abstract class is an extra that nothing refers to.
        xcrun nm -m "$tmp/c$half.o" | grep ' external ' | grep -v 'undefined\|weak' | awk '{print $NF}' | sort -u > "$tmp/want"
        xcrun nm -gUj "$tmp/h$half.o" | sort -u > "$tmp/have"
        comm -23 "$tmp/want" "$tmp/have" > "$tmp/missing"
        test ! -s "$tmp/missing" || { echo "missing names in $name $half" >&2; cat "$tmp/missing" >&2; exit 1; }
    done
    for a in h c; do for b in h c; do
        "${clang[@]}" "$tmp/main.o" "$tmp/${a}0.o" "$tmp/${b}1.o" -o "$tmp/run"
        "$tmp/run" || { echo "failed: $name -O$level $a$b" >&2; exit 1; }
    done; done
}

reject() {
    local reason=$1 code=$2
    shift 2
    printf '%s\n' "$code" > "$tmp/bad.cpp"
    rm -f "$tmp/bad.o"
    if "$cc" --abi=itanium -c -std=c++20 "-O$level" "$@" "$tmp/bad.cpp" -o "$tmp/bad.o" > "$tmp/log" 2>&1; then
        echo "accepted: $code" >&2
        exit 1
    fi
    grep -Fq -- "$reason" "$tmp/log" || { cat "$tmp/log" >&2; exit 1; }
    test ! -e "$tmp/bad.o"
}

test_pairs() {
    pairs basic TRACKED
    pairs poly DERIVED
    pairs stl OTHER
    pairs passing CALLER

    # Array cookies, shared with itanium.sh. Every hypercc and Clang pairing of
    # the files that call new[] and the files that call delete[].
    local dir a b half
    dir=$(dirname "$src")
    "${clang[@]}" "-O$level" -c "$dir/itanium-array-main.cpp" -o "$tmp/array.o"
    local part
    for part in itanium-array itanium-array-sized; do for half in MAKES DROPS; do
        native "-O$level" "-D$half" "$dir/$part.cpp" -o "$tmp/h-$half-$part.o"
        "${clang[@]}" "-O$level" "-D$half" -c "$dir/$part.cpp" -o "$tmp/c-$half-$part.o"
    done; done
    for a in h c; do for b in h c; do
        "${clang[@]}" "$tmp/array.o" "$tmp/$a"-MAKES-*.o "$tmp/$b"-DROPS-*.o -o "$tmp/run"
        "$tmp/run" || { echo "failed: array -O$level $a$b" >&2; exit 1; }
    done; done
}
test_library() {
    # libc++ supplies the facet ID through an extern template instantiation.
    printf '%s\n' '#include <locale>' 'const void* facet() { return &std::collate<char>::id; }' > "$tmp/facet.cpp"
    native "-O$level" "$tmp/facet.cpp" -o "$tmp/facet.o"
    xcrun nm -uj "$tmp/facet.o" | grep '7collateIcE2idE$' >/dev/null
    # Load-time initialization, thread-safe local statics and exit order.
    native "-O$level" "$src/init.cpp" -o "$tmp/init.o"
    "${clang[@]}" "-O$level" -c "$src/init.cpp" -o "$tmp/init-clang.o"
    for o in init init-clang; do
        "${clang[@]}" "$src/init-main.cpp" "$tmp/$o.o" -o "$tmp/run"
        "$tmp/run" > "$tmp/$o.txt"
    done
    cmp "$tmp/init.txt" "$tmp/init-clang.txt"

    # Variadic calls to other files and the C library, and synthesized comparisons.
    for name in variadic equal; do
        native "-O$level" "$src/$name.cpp" -o "$tmp/$name.o"
        "${clang[@]}" "$src/$name-main.cpp" "$tmp/$name.o" -o "$tmp/run"
        "$tmp/run"
    done

    # Standard classes have the sizes Clang gives them.
    native "-O$level" "$src/layout.cpp" -o "$tmp/layout.o"
    "${clang[@]}" "-O$level" -c "$src/layout.cpp" -o "$tmp/layout-clang.o"
    for o in layout layout-clang; do
        "${clang[@]}" "$src/layout-main.cpp" "$tmp/$o.o" -o "$tmp/run"
        "$tmp/run" > "$tmp/$o.txt"
    done
    cmp "$tmp/layout.txt" "$tmp/layout-clang.txt"
}
test_ios() {
    # Simulator and device: compile, check the platform and link. Not run.
    for target in "iphonesimulator arm64-ios-simulator arm64-apple-ios16.0-simulator 7" "iphoneos arm64-ios arm64-apple-ios16.0 2"; do
        read -r name emit triple platform <<< "$target"
        ios=$(xcrun --sdk "$name" --show-sdk-path)
        for part in basic: basic:-DTRACKED poly: poly:-DDERIVED stl: stl:-DOTHER; do
            flag=${part#*:}
            "$cc" "--emit-macho=$emit" --abi=itanium -c -std=c++20 "-O$level" -stdlib=libc++ -isysroot "$ios" \
                ${flag:+"$flag"} "$src/${part%%:*}.cpp" -o "$tmp/ios-${part%%:*}$flag.o"
            xcrun otool -l "$tmp/ios-${part%%:*}$flag.o" | grep "platform $platform" >/dev/null
        done
        if [[ $name == iphoneos ]]; then
            for o in "$tmp"/ios-*.o; do xcrun otool -tv "$o"; done > "$tmp/code"
            if grep -Eq '[[:space:]](cas[a-z]*|ldadd[a-z]*|swp[a-z]*)[[:space:]]|[[:space:]][wx]18([^0-9]|$)' "$tmp/code"; then
                echo "device code uses LSE or x18" >&2
                exit 1
            fi
        fi
        for part in basic:-DTRACKED poly:-DDERIVED stl:-DOTHER; do
            base=${part%%:*}
            xcrun --sdk "$name" clang++ -target "$triple" -std=c++20 "$src/$base-main.cpp" \
                "$tmp/ios-$base.o" "$tmp/ios-$base${part#*:}.o" -o "$tmp/ios-app"
            xcrun vtool -show-build "$tmp/ios-app" | grep 'minos 16.0' >/dev/null
        done
        rm "$tmp"/ios-*
    done
}
test_options() {
    # An export list selects one overload by its native name.
    printf 'int f(int x) { return x; } int f(long x) { return int(x) + 1; }\n' > "$tmp/over.cpp"
    native "-O$level" --export=_Z1fl "$tmp/over.cpp" -o "$tmp/over.o"
    test "$(xcrun nm -gUj "$tmp/over.o")" = __Z1fl

    printf 'struct A { int g() const { return 7; } int h() const { return 8; } }; int use(const A& a) { return a.g(); }\n' > "$tmp/inline.cpp"
    native "-O$level" --export=_ZNK1A1gEv "$tmp/inline.cpp" -o "$tmp/inline.o"
    test "$(xcrun nm -gUj "$tmp/inline.o")" = __ZNK1A1gEv

    reject 'does not support exceptions' 'int f() { throw 1; }'
    reject 'virtual bases' 'struct A { virtual int g() { return 1; } }; struct B : virtual A { int x; }; int f() { B b; return b.g(); }'
    reject 'pointers to member functions' 'struct A { int g(); }; int A::g() { return 1; } using P = int (A::*)(); P f() { return &A::g; }'
    reject 'cannot share' 'inline int total; int f() { return ++total; }'
    reject 'cannot share' 'inline int& n() { static int x; return x; } int f() { return ++n(); }'
    reject 'cannot share' 'template<class T> T slot; int f() { return ++slot<int>; }'
    reject 'cannot share' 'template<class T> struct S { static int n; }; template<class T> int S<T>::n; int f() { return ++S<int>::n; }'
    reject 'cannot share' 'inline int g() { return []{ static int n; return ++n; }(); } int f() { return g(); }'
    reject 'cannot share' $'#include <memory>\nstruct R { int n; }; inline int g() { static const auto r = std::make_shared<R>(); return ++r->n; } int f() { return g(); }'
    reject 'cannot share' 'int next(); inline int g() { static const int n = next(); return n; } int f() { return g(); }'
    reject 'cannot share' 'struct R { int n; R(): n(42) {} }; inline int g() { static const R r{}; return r.n; } int f() { return g(); }'
    reject 'cannot share' 'template<class T> struct S { static int n; }; template<class T> int S<T>::n; extern template struct S<int>; int f() { return ++S<long>::n; }'
    printf '%s\n' 'template<class T> struct S { static int n; }; template<class T> int S<T>::n;' \
        'extern template struct S<int>; int f() { return ++S<int>::n; }' > "$tmp/extern.cpp"
    "$cc" --abi=itanium -c -std=c++20 "-O$level" "$tmp/extern.cpp" -o "$tmp/extern.o"
    xcrun nm -uj "$tmp/extern.o" | grep -Fx '__ZN1SIiE1nE' >/dev/null
    reject 'pointers to members' 'struct A { int x; }; int f(A& a, int A::*p) { return a.*p; }'
    reject 'pointers to member functions' 'struct A { int g(); }; struct T { int (A::*p)(); }; T t = {&A::g};'
    reject 'pointers to member functions' 'struct A { int g(); }; struct T { int (A::*p)(); }; void f(T& t) { t.p = &A::g; }'
    reject 'pointers to member functions' 'struct A { int g(); }; struct T { int (A::*p)(); }; int f(T& t, A& a) { return (a.*t.p)(); }'
    for code in 'struct S { V v; }; float f(S s) { return s.v[0]; }' 'struct T { V v[2]; }; T f() { return {}; }' \
        'struct B { V v; }; struct S : B { }; struct U { S s; int n; }; int f(U u) { return u.n; }'; do
        reject 'across the boundary' "typedef float V __attribute__((vector_size(16))); $code"
    done
    reject 'need -stdlib=libc++' $'#include <string>\nint f(const std::string& s) { return int(s.size()); }'
    reject 'no definition has this native name' 'int f() { return 1; }' --export=_Z1gv
    reject 'variadic' 'int f(int (*g)(int, ...)) { return g(1, 2); }'
    reject 'TLS' 'thread_local volatile int t; int f() { return t; }'
    reject '::delete' 'struct A { virtual ~A(); }; void f(A* a) { ::delete a; }'
    reject 'does not define' 'namespace { int g(); } int f() { return g(); }'
}

for level in $levels; do for part in $parts; do "test_$part"; done; done
echo "Mach-O Itanium C++ tests passed (-O $levels: $parts)"
