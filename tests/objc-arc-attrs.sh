#!/bin/bash
# Usage: objc-arc-attrs.sh HYPERCC. Exercises objc_returns_inner_pointer,
# ns_consumed, ns_consumes_self, and objc_method_family across Foundation and
# bidirectional Clang/hypercc ARC calls at -O0 and -O3 in .m and .mm.
set -euo pipefail
hc=$(cd "$(dirname "${1:?pass hypercc}")" && pwd)/$(basename "$1")
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
cp tests/objc/host.c tests/objc/arc-attrs.m tests/objc/arc-attrs-peer.m "$work"
cd "$work"
SDK=$(xcrun --sdk macosx --show-sdk-path)
cc=(xcrun clang -isysroot "$SDK" -mmacosx-version-min=11 -w)
"${cc[@]}" -c host.c -o host.o
"${cc[@]}" -fobjc-arc -c arc-attrs-peer.m -o peer.o
cp arc-attrs.m arc-attrs.mm

for opt in -O0 -O3; do
    for src in arc-attrs.m arc-attrs.mm; do
        out=${src//./_}$opt
        FTLC_VERIFY_IR=1 "$hc" --cache=off --emit-macho=arm64-macos -isysroot "$SDK" -fobjc-arc $opt "$src" -o "$out.o"
        "${cc[@]}" host.o peer.o "$out.o" -framework Foundation -lc++ -o "$out"
        ./"$out"
    done
done
echo "Objective-C ARC attribute tests passed"
