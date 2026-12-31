#!/usr/bin/env bash
# Apple silicon host with Xcode and the iOS Simulator SDK.
set -euo pipefail
cc=${1:?usage: bash tests/macho-fortify.sh /path/to/hypercc}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
sdk=$(xcrun --sdk iphonesimulator --show-sdk-path)
tests=$(cd "$(dirname "$0")" && pwd)
cp "$tests/fortify-subobjects.h" "$tmp/"
sim=(-target arm64-apple-ios16.0-simulator -isysroot "$sdk")
cat >"$tmp/probe.c" <<'EOF'
#include <string.h>
#include <stdio.h>
#include "fortify-subobjects.h"
#ifdef __cplusplus
extern "C"
#endif
int probe(int op, const char *s, size_t n) {
    if (op >= 9) return subobjects(op, s);
    char out[16];
    if (op == 0) { memcpy(out + 2, s, n); return out[2]; }
    if (op == 1) { memmove(out, s, n); return out[0]; }
    if (op == 2) { memset(out, 42, n); return out[0]; }
    if (op == 3) return snprintf(out, n, "%s%d", s, 42);
    if (op == 5) {
        char rows[2][8];
        if (__builtin_object_size(rows[0], 0) != 16 || __builtin_object_size(rows[0] + 2, 1) != 6) return -1;
        strcpy(rows[0], s);
        return rows[0][0];
    }
    return (int)strlcpy(out, s, n);
}
EOF
cat >"$tmp/client.c" <<'EOF'
#include <stddef.h>
extern int probe(int, const char *, size_t);
int main(void) {
    return probe(0, "abc", 3) != 'a' || probe(1, "abc", 3) != 'a' || probe(2, "abc", 3) != 42
        || probe(3, "abc", 8) != 5 || probe(4, "abc", 8) != 3;
}
EOF
cat >"$tmp/bound.c" <<'EOF'
#include <stddef.h>
extern int probe(int, const char *, size_t);
static size_t observed;
char *__strcpy_chk(char *d, const char *s, size_t bound) {
    observed = bound;
    return __builtin_strcpy(d, s);
}
void *__memcpy_chk(void *d, const void *s, size_t n, size_t bound) {
    observed = bound;
    return __builtin_memcpy(d, s, n);
}
int main(void) {
    return probe(0, "abc", 3) != 'a' || observed != 14 || probe(5, "abc", 0) != 'a' || observed != 8
        || probe(9, "abc", 0) != 'a' || observed != 4 || probe(10, "abc", 0) != 'a' || observed != 4
        || probe(11, "abc", 0) != 'a' || observed != 12 || probe(12, "abc", 0) != 'a' || observed != 4;
}
EOF
checks() {
    nm -u "$1" | awk '/^___.*_chk$/ {print}' | LC_ALL=C sort
}
for lang in c objective-c c++ objective-c++; do
    flags=(-x "$lang")
    native=()
    case $lang in
        c) native=(--export-all-c) ;;
        c++) flags+=(-std=c++20 -fno-exceptions); native=(--abi=itanium -c -stdlib=libc++) ;;
        objective-c++) flags+=(-std=c++20 -fno-exceptions) ;;
    esac
    "$cc" -j1 --cache=off --emit-macho=arm64-ios-simulator -isysroot "$sdk" "${native[@]}" \
        "${flags[@]}" "$tests/fortify-names.c" -o "$tmp/names.o"
    nm -g "$tmp/names.o" >"$tmp/names"
    grep -q ' T _strlcpy$' "$tmp/names"
    grep -q ' U _poll$' "$tmp/names"
    grep -q ' U _send$' "$tmp/names"
    if grep -q '_chk$' "$tmp/names"; then exit 1; fi
    for level in 0 3; do
        args=("${flags[@]}" -O"$level" "$tmp/probe.c")
        clang "${sim[@]}" "${args[@]}" -c -o "$tmp/ref.o"
        "$cc" -j1 --cache=off --emit-macho=arm64-ios-simulator -isysroot "$sdk" \
            "${native[@]}" "${args[@]}" -o "$tmp/probe.o"
        checks "$tmp/ref.o" >"$tmp/expected"
        checks "$tmp/probe.o" >"$tmp/actual"
        diff -u "$tmp/expected" "$tmp/actual"
        # Darwin's secure headers explicitly exclude __cplusplus.
        case $lang in
            c|objective-c) grep -qx ___memcpy_chk "$tmp/actual" ;;
            *) test ! -s "$tmp/actual" ;;
        esac
        clang "${sim[@]}" -dynamiclib "$tmp/probe.o" -o "$tmp/probe.dylib"
        echo "PASS iOS Simulator $lang O$level SDK defaults and link"
    done
done
for level in 0 3; do
    "$cc" -j1 --cache=off --emit-macho=arm64-macos --export-all-c -O"$level" "$tmp/probe.c" -o "$tmp/mac.o"
    clang "$tmp/client.c" "$tmp/mac.o" -o "$tmp/client"
    "$tmp/client"
    # Also inspect the fourth ABI argument. Merely importing the symbol
    # would still pass if every bound were the unknown-size sentinel.
    clang "$tmp/bound.c" "$tmp/mac.o" -o "$tmp/bound"
    "$tmp/bound"
    clang -O"$level" -c "$tmp/probe.c" -o "$tmp/control.o"
    clang "$tmp/bound.c" "$tmp/control.o" -o "$tmp/control"
    "$tmp/control"
done
if "$cc" -j1 --cache=off --emit-macho=arm64-macos --export-all-c "$tests/fortify-late.c" \
    -o "$tmp/late.o" 2>"$tmp/error"; then exit 1; fi
grep -q "cannot define 'strlcpy' after a fortified call" "$tmp/error" || { cat "$tmp/error"; exit 1; }
"$cc" -j1 --cache=off --emit-macho=arm64-macos --macho-closed --export=probe "$tmp/probe.c" -o "$tmp/closed.o"
clang "$tmp/client.c" "$tmp/closed.o" -o "$tmp/closed"
"$tmp/closed"
cat >"$tmp/import.c" <<'EOF'
int other(void) __attribute__((import_name("__memcpy_chk")));
int probe(void) { return other(); }
EOF
if "$cc" -j1 --cache=off --emit-macho=arm64-macos --macho-closed --export=probe \
    "$tmp/import.c" -o "$tmp/import.o" 2>"$tmp/error"; then exit 1; fi
grep -q 'forbids user imports' "$tmp/error" || { cat "$tmp/error"; exit 1; }
"$cc" -j1 --cache=off --emit-macho=arm64-ios-simulator -isysroot "$sdk" -x objective-c \
    -D_FORTIFY_SOURCE=0 "$tmp/probe.c" -o "$tmp/off.o"
checks "$tmp/off.o" >"$tmp/off"
test ! -s "$tmp/off"
