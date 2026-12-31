#!/bin/bash
set -euo pipefail
hc=$(cd "$(dirname "${1:?pass hypercc}")" && pwd)/$(basename "$1")
work=$(mktemp -d "${TMPDIR:-/tmp}/objc-mixed.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
cd "$work"
sdk=$(xcrun --sdk macosx --show-sdk-path)
cat > refs.cpp <<'EOF'
#include <exception>
void raisePeer(int);
int inspectRef(std::exception&);
int inspectRef(const std::exception&);
template<class E> static int catchRef(int n) {
    try { raisePeer(n); }
    catch (E e) { return inspectRef(e); }
    return 0;
}
int catchMutable(int n) { return catchRef<std::exception&>(n); }
int catchConst(int n) { return catchRef<const std::exception&>(n); }
int catchDirect(int n) {
    try { raisePeer(n); }
    catch (std::exception& e) { return inspectRef(e); }
    return 0;
}
EOF
cp refs.cpp refs.mm
cat > refs-peer.cpp <<'EOF'
#include <cassert>
#include <exception>
int catchMutable(int), catchConst(int), catchDirect(int);
struct First { virtual ~First() = default; };
struct Offset : First, std::exception { int value = 17; };
static std::exception_ptr saved;
void raisePeer(int n) {
    if (n == 1) throw Offset{};
    if (n == 2) throw 42;
}
int inspectRef(std::exception& e) {
    auto* p = dynamic_cast<Offset*>(&e);
    assert(p && static_cast<void*>(p) != static_cast<void*>(&e));
    saved = std::current_exception();
    return ++p->value;
}
int inspectRef(const std::exception& e) { return dynamic_cast<const Offset&>(e).value; }
int main() {
    assert(catchMutable(0) == 0 && catchConst(1) == 17);
    assert(catchDirect(1) == 18 && catchMutable(1) == 18);
    try { std::rethrow_exception(saved); }
    catch (const Offset& e) { assert(e.value == 18); }
    try { catchMutable(2); return 1; }
    catch (int n) { assert(n == 42); }
}
EOF
cat > api.h <<'EOF'
#include <exception>
#include <functional>
#import <Foundation/Foundation.h>
int invoke(const std::function<void()>& f);
int typedOnly(const std::function<void()>& f);
int catchAll(const std::function<void()>& f);
extern int released, destroyed;
EOF
cat > unit.mm <<'EOF'
#include "api.h"
@interface LocalOwner : NSObject
@end
@implementation LocalOwner
- (void)dealloc { ++released; }
@end
struct Guard { ~Guard() { ++destroyed; } };
int typedOnly(const std::function<void()>& f) {
    try { Guard guard; f(); }
    catch (const std::exception&) { return 1; }
    return 0;
}
int catchAll(const std::function<void()>& f) {
    try { f(); }
    catch (...) { return 1; }
    return 0;
}
static int inspect(const std::exception& e) {
    try {
        std::rethrow_if_nested(e);
    } catch (const std::exception& nested) {
        return nested.what()[0] == 'i' && e.what()[0] == 'o' ? 5 : -1;
    } catch (...) {
        return -2;
    }
    return e.what()[0] == 'c' ? 3 : -3;
}
int invoke(const std::function<void()>& f) {
    try {
        @try {
            LocalOwner *owner = [LocalOwner new];
            Guard guard;
            f();
            return owner ? 0 : -4;
        } @catch (NSException *e) {
            return [e.name isEqual:@"Foundation"] ? 1 : -5;
        } @catch (id) {
            return 2;
        }
    } catch (const std::exception& e) {
        return inspect(e);
    } catch (...) {
        return 4;
    }
}
EOF
cat > peer.mm <<'EOF'
#include "api.h"
#include <stdexcept>
#include <cstdio>
#include <cstdlib>
struct First { virtual ~First() = default; };
struct Offset : First, std::runtime_error { Offset() : std::runtime_error("cpp") {} };
int released, destroyed;
static void check(int want, const std::function<void()>& f) {
    released = destroyed = 0;
    int got = invoke(f);
    if (got != want || released != 1 || destroyed != 1) {
        std::fprintf(stderr, "expected %d, got %d, released %d, destroyed %d\n", want, got, released, destroyed);
        std::exit(1);
    }
}
int main() {
    @autoreleasepool {
        check(0, [] {});
        check(1, [] { [NSException raise:@"Foundation" format:@"test"]; });
        check(2, [] { @throw @"object"; });
        check(3, [] { throw std::runtime_error("cpp"); });
        check(3, [] { throw Offset(); });
        check(4, [] { throw 7; });
        check(5, [] {
            try { throw std::logic_error("inner"); }
            catch (...) { std::throw_with_nested(std::runtime_error("outer")); }
        });
        if (catchAll([] { @throw @"object"; }) != 1) return 2;
        if (typedOnly([] { throw Offset(); }) != 1) return 3;
        destroyed = 0;
        try {
            typedOnly([] { throw 42; });
            return 4;
        } catch (int value) {
            if (value != 42 || destroyed != 1) return 5;
        }
    }
}
EOF
exports() { xcrun nm -gm "$1" | awk '/ external / && !/undefined|weak/ {print $NF}' | sort; }
for opt in -O0 -O3; do
    flags=(-isysroot "$sdk" -std=c++20 -fobjc-arc "$opt")
    for lang in cpp mm; do
        FTLC_VERIFY_IR=1 "$hc" --cache=off -j2 --abi=itanium -c -stdlib=libc++ -fexceptions \
            -isysroot "$sdk" -std=c++20 "$opt" "refs.$lang" -o refs.o
        xcrun nm -uj refs.o > imports
        grep -qx __ZTISt9exception imports
        xcrun clang++ -std=c++20 "$opt" refs-peer.cpp refs.o -lobjc -o refs
        ./refs
    done
    FTLC_VERIFY_IR=1 "$hc" --cache=off -j2 --abi=itanium -c -stdlib=libc++ "${flags[@]}" unit.mm -o unit.o
    xcrun clang++ "${flags[@]}" -c unit.mm -o reference.o
    diff -u <(exports reference.o) <(exports unit.o)
    xcrun clang++ "${flags[@]}" peer.mm unit.o -framework Foundation -o run
    ./run
    for type in int 'std::exception' 'volatile std::exception&' 'const volatile std::exception&' \
        'std::exception&&' 'const std::exception&&'; do
        printf '%s\n' '#include <exception>' "void f() { try {} catch ($type e) {} }" > bad.mm
        if "$hc" --cache=off -j2 --abi=itanium -c -stdlib=libc++ "${flags[@]}" bad.mm -o bad.o >log 2>&1; then
            echo "accepted unsupported catch ($type)" >&2
            exit 1
        fi
        grep -q 'native C++ catch supports' log || { cat log; exit 1; }
    done
    cat > bad.mm <<'EOF'
#include <exception>
struct Other : std::exception {};
template<class E> void bad() { try {} catch (E e) {} }
void f() { bad<Other&>(); }
EOF
    if "$hc" --cache=off -j2 --abi=itanium -c -stdlib=libc++ "${flags[@]}" bad.mm -o bad.o >log 2>&1; then
        echo 'accepted unsupported derived handler in a template' >&2
        exit 1
    fi
    grep -q 'native C++ catch supports' log || { cat log; exit 1; }
    echo 'void f() { try {} catch (...) { throw; } }' > bad.mm
    if "$hc" --cache=off -j2 --abi=itanium -c -stdlib=libc++ "${flags[@]}" bad.mm -o bad.o >log 2>&1; then
        echo "accepted C++ rethrow" >&2
        exit 1
    fi
    grep -q 'cannot throw or rethrow' log || { cat log; exit 1; }
    echo "Mixed Objective-C++ catches passed $opt"
done
