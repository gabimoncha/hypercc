#!/usr/bin/env bash
# bash tests/mobile-cxx-standard.sh build/hypercc apple
# bash tests/mobile-cxx-standard.sh build/hypercc-x64-android android
set -euo pipefail
hc=$(cd "$(dirname "${1:?pass hypercc}")" && pwd)/$(basename "$1")
target=${2:?pass apple or android}
work=$(mktemp -d "${TMPDIR:-/tmp}/mobile-cxx-standard.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
cd "$work"
export FTLC_VERIFY_IR=1
flags=(--cache=off -j1 --abi=itanium -c -fno-exceptions)
case "$target" in
    apple) flags+=(--emit-macho=arm64-ios-simulator -stdlib=libc++ -isysroot "$(xcrun --sdk iphonesimulator --show-sdk-path)" -DSDK);;
    android) ;;
    *) exit 2;;
esac
cat >dialect.cpp <<'EOF'
#if __cplusplus != EXPECTED
#error wrong C++ standard
#endif
#if defined(__STRICT_ANSI__) != STRICT
#error wrong GNU dialect
#endif
#if defined(__cpp_exceptions) || defined(__EXCEPTIONS)
#error exceptions disabled
#endif
#if defined(__cpp_if_constexpr) != (STD >= 17) || defined(__cpp_structured_bindings) != (STD >= 17)
#error wrong C++17 features
#endif
#if defined(__cpp_concepts) != (STD >= 20) || defined(__cpp_char8_t) != (STD >= 20)
#error wrong C++20 features
#endif
#if defined(__cpp_if_consteval) != (STD >= 23) || defined(__cpp_size_t_suffix) != (STD >= 23)
#error wrong C++23 features
#endif
#if __cpp_constexpr != CONSTEXPR
#error wrong constexpr revision
#endif
#ifdef SDK
#include <version>
#if _LIBCPP_STD_VER != STD
#error libc++ dialect mismatch
#endif
#endif
#if defined(__cpp_lib_optional) != (STD >= 17) || defined(__cpp_lib_span) != (STD >= 20) || defined(__cpp_lib_expected) != (STD >= 23)
#error wrong library features
#endif
extern "C" long dialect() { return __cplusplus; }
EOF
for spec in 14:201402:201304 17:201703:201603 20:202002:202002 23:202302:202211; do
    IFS=: read -r std expected revision <<<"$spec"
    for dialect in c++ gnu++; do
        strict=0
        if [[ $dialect == c++ ]]; then strict=1; fi
        "$hc" "${flags[@]}" -std=c++23 "-std=$dialect$std" "-DEXPECTED=${expected}L" \
            "-DSTD=$std" "-DSTRICT=$strict" "-DCONSTEXPR=$revision" dialect.cpp -o dialect.o
        test -s dialect.o
        echo "PASS $target $dialect$std $expected"
    done
done
echo 'int f() { return 1; }' >bad.cpp
for bad in c++18 gnu++25 c17; do
    if "$hc" "${flags[@]}" "-std=$bad" bad.cpp -o bad.o >log 2>&1; then exit 1; fi
    grep -Eq 'unknown language standard|does not match the native input language' log
done
if [[ $target == apple ]]; then
    cp dialect.cpp dialect.mm
    "$hc" "${flags[@]}" -fobjc-arc -std=gnu++17 -DEXPECTED=201703L -DSTD=17 -DSTRICT=0 \
        -DCONSTEXPR=201603 dialect.mm -o dialect-mm.o
    # No directives or macro uses. The lexer must still populate the -dM table.
    for spec in 1y:201402 1z:201703 2a:202002 2b:202302 2c:202400; do
        "$hc" --cache=off -j1 -E -dM "-std=gnu++${spec%:*}" bad.cpp >macros
        grep -Fxq "#define __cplusplus ${spec#*:}L" macros
    done
    "$hc" --cache=off -j1 -E -dM bad.cpp >macros
    grep -Fxq '#define __cplusplus 202302L' macros
    FTLC_LIBIMAGE='' "$hc" --cache=off -j1 -E -dM -std=c++17 bad.cpp >macros
    grep -Fxq '#define __cplusplus 201703L' macros
    "$hc" --cache=off -j1 -E -dM -std=gnu17 -x c bad.cpp >macros
    grep -Fxq '#define __STDC_VERSION__ 201710L' macros
    if grep -q '^#define __cplusplus ' macros; then exit 1; fi
    # Standalone serialized units share the original C++23 preprocessing mode.
    echo 'long other(); int main() { return __cplusplus != 202302L || other() != 202302L; }' >main.cpp
    echo 'long other() { return __cplusplus; }' >other.cpp
    "$hc" --cache=off -j1 -std=c++17 -c main.cpp -o main.o
    "$hc" --cache=off -j1 -std=c++20 -c other.cpp -o other.o
    "$hc" --cache=off -j1 main.o other.o -o mixed
    ./mixed
fi
