#!/usr/bin/env bash
# Apple silicon with Xcode. Usage: bash tests/macho-frameworks.sh build/hypercc
set -euo pipefail
hc=$(cd "$(dirname "${1:?pass hypercc}")" && pwd)/$(basename "$1")
work=$(mktemp -d "${TMPDIR:-/tmp}/macho-frameworks.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
cd "$work"
export FTLC_VERIFY_IR=1
sdk=$(xcrun --sdk macosx --show-sdk-path)
mkdir -p first/Probe.framework/{Headers,PrivateHeaders} second/Probe.framework/Headers \
    first/Probe.framework/Frameworks/Child.framework/Headers inc/Probe
echo '#define CHILD 2' >first/Probe.framework/Frameworks/Child.framework/Headers/Child.h
echo '#define DETAIL 40' >first/Probe.framework/PrivateHeaders/Detail.h
echo '#error wrong framework' >second/Probe.framework/Headers/Probe.h
echo '#define ANSWER 17' >inc/Probe/Probe.h
echo '#error -F treated as -I' >first/Loose.h
cat >first/Probe.framework/Headers/Probe.h <<'EOF'
#include <Child/Child.h>
#include "Probe/Detail.h"
#define ANSWER (CHILD + DETAIL)
EOF
cat >probe.c <<'EOF'
#if __LITTLE_ENDIAN__ != 1 || defined(__BIG_ENDIAN__) || __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error wrong Apple byte order
#endif
#ifdef __OBJC__
#error C and C++ must not enter Objective-C mode
#endif
#if !__has_include(<Probe/Probe.h>) || !__has_include("Probe/Detail.h")
#error missing framework
#endif
#if __has_include(<Probe/Missing.h>) || __has_include(<Loose.h>)
#error false positive
#endif
#if !__has_include(<Foundation/Foundation.h>)
#error missing SDK framework
#endif
#include <Probe/Detail.h>
#include <Probe/Probe.h>
#if ANSWER != EXPECTED || DETAIL != 40
#error wrong search order
#endif
#ifdef __cplusplus
extern "C" int framework_cpp() { return ANSWER; }
#else
int framework_c(void) { return ANSWER; }
#endif
EOF
cp probe.c probe.cpp
cat >main.c <<'EOF'
int framework_c(void), framework_cpp(void);
int main(void) { return framework_c() != 42 || framework_cpp() != 17; }
EOF
cat >probe.m <<'EOF'
#import <Foundation/Foundation.h>
#import <Probe/Probe.h>
int framework_objc(void) { return ANSWER; }
EOF
flags=(--cache=off -j2 -isysroot "$sdk")
for opt in -O0 -O3; do
    "$hc" "${flags[@]}" "$opt" --emit-macho=arm64-macos --export=framework_c \
        -Ffirst -Iinc -F second -DEXPECTED=42 -MMD -MF probe.d probe.c -o c.o
    grep -q 'Probe.framework/Headers/Probe.h' probe.d
    grep -q 'Child.framework/Headers/Child.h' probe.d
    "$hc" "${flags[@]}" "$opt" --abi=itanium -c -std=c++20 -stdlib=libc++ -fno-exceptions \
        -Iinc -F first -Fsecond -DEXPECTED=17 probe.cpp -o cpp.o
    xcrun clang main.c c.o cpp.o -o run
    ./run
done
sim=(--cache=off -j2 --emit-macho=arm64-ios-simulator -mios-simulator-version-min=16.4
    -isysroot "$(xcrun --sdk iphonesimulator --show-sdk-path)" -F first -DEXPECTED=42)
"$hc" "${sim[@]}" --export-all-c probe.c -o sim-c.o
"$hc" "${sim[@]}" --abi=itanium -c -std=c++20 -stdlib=libc++ -fno-exceptions probe.cpp -o sim-cpp.o
xcrun nm -gUj sim-c.o | grep -Fx _framework_c >/dev/null
xcrun nm -gUj sim-cpp.o | grep -Fx _framework_cpp >/dev/null
for obj in sim-c.o sim-cpp.o; do
    xcrun vtool -show-build "$obj" | grep -E 'minos +16\.4$' >/dev/null
done
cat >sdk.cpp <<'EOF'
#include <CoreGraphics/CGImage.h>
#include <libkern/OSByteOrder.h>
int probe(void) { return OSSwapLittleToHostInt32(42); }
EOF
cat >first/Probe.framework/Headers/Warn.h <<'EOF'
enum One { A = 1 };
enum Two { B = 2 };
static inline int combine() { return A | B; }
EOF
cat >user.cpp <<'EOF'
#include <Probe/Warn.h>
int probe(void) { return combine(); }
EOF
cp sdk.cpp sdk.mm
cp user.cpp user.mm
check=("${sim[@]}" --abi=itanium -c -std=c++20 -stdlib=libc++ -fno-exceptions -Werror=deprecated-enum-enum-conversion)
for ext in cpp mm; do
    "$hc" "${check[@]}" "sdk.$ext" -o sdk.o
    if "$hc" "${check[@]}" "user.$ext" -o user.o >log 2>&1; then exit 1; fi
    grep -q 'Probe.framework/Headers/Warn.h:.*error:.*deprecated-enum-enum-conversion' log
done
"$hc" "${flags[@]}" --emit-macho=arm64-macos -fobjc-arc -F first probe.m -o objc.o
"$hc" "${flags[@]}" -E -F first -DEXPECTED=42 probe.cpp -o probe.i
if "$hc" "${flags[@]}" --emit-macho=arm64-macos -F first -fobjc-arc probe.c -o bad.o >log 2>&1; then exit 1; fi
grep -q -- '-fobjc-arc requires Objective-C input' log
echo 'PASS Apple framework lookup, dependencies, SDK and Objective-C'
