#!/bin/bash
# Usage: objc-classes.sh HYPERCC. Compiles classes, properties, protocols and
# ARC at -O0 and -O3, runs them under Foundation, and compares what the runtime
# reads from each class with Clang's output. Run from the repository root.
set -euo pipefail
hc=$(cd "$(dirname "${1:?pass hypercc}")" && pwd)/$(basename "$1")
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
cp tests/objc/* "$work"
xcrun clang++ -std=c++20 -mmacosx-version-min=11 -c src/os/macos/closed.cpp -o "$work/closed.o"
cd "$work"
SDK=$(xcrun --sdk macosx --show-sdk-path)
export hc work SDK
cc=(xcrun clang -isysroot "$SDK" -mmacosx-version-min=11 -w)
"${cc[@]}" -c calls-peer.c & "${cc[@]}" -fobjc-arc -c blocks-peer.m & "${cc[@]}" -c host.c & "${cc[@]}" -fobjc-arc runtime-dump.m -framework Foundation -o dump & wait
for f in classes arc libc patterns lifetimes blocks; do
    # Objective-C++ uses the same programs. The host calls run() by its C name.
    sed -e 's/^int run(void)/extern "C" int run(void)/' -e 's/^__attribute__((ns_returns_retained)) T/static &/' $f.m > $f-cxx.mm
done
run() { # source, optimization, flags
    src=$1 opt=$2; shift 2; out=${src%.*}$opt${1:-}
    FTLC_VERIFY_IR=1 "$hc" --cache=off --emit-macho=arm64-macos -isysroot "$SDK" $opt "$@" $src -o $out.o
    xcrun clang -isysroot "$SDK" -mmacosx-version-min=11 host.o calls-peer.o blocks-peer.o closed.o $out.o -framework Foundation -lc++ -o $out
    ./$out > $out.txt 2>&1 || { echo "$src $opt $*"; cat $out.txt; return 1; }
}
matches() { # source, first class, protocols, flags after --
    src=$1; shift; names=(); while [ $# -gt 0 ] && [ "$1" != -- ]; do names+=("$1"); shift; done; shift
    "$hc" --cache=off --emit-macho=arm64-macos -isysroot "$SDK" "$@" $src -o $src.h.o
    xcrun clang -w -isysroot "$SDK" -mmacosx-version-min=11 "$@" -c $src -o $src.c.o
    for k in h c; do
        xcrun clang -isysroot "$SDK" -mmacosx-version-min=11 -dynamiclib $src.$k.o -framework Foundation -lc++ -o $src.$k.dylib
        ./dump "$work/$src.$k.dylib" "${names[@]}" > $src.$k.txt
    done
    diff $src.c.txt $src.h.txt
}
simulator() { # A dylib link by Apple's linker resolves every class and selector.
    sdk=$(xcrun --sdk iphonesimulator --show-sdk-path)
    "$hc" --cache=off --emit-macho=arm64-ios-simulator -isysroot "$sdk" "$@" -o "$1.sim.o"
    xcrun --sdk iphonesimulator clang -target arm64-apple-ios16.0-simulator -dynamiclib "$1.sim.o" -framework Foundation -lc++ -o "$1.sim.dylib"
}
export -f run matches simulator
{
    for opt in -O0 -O3; do
        echo "run records.m $opt -fobjc-arc"
        echo "run arc-unwind.m $opt -fobjc-arc"
        echo "run fields.mm $opt -fobjc-arc"
        for f in blocks.m blocks-cxx.mm patterns.m patterns-cxx.mm classes.m classes-cxx.mm calls.m libc.m libc-cxx.mm cxx.mm; do echo "run $f $opt"; done
        for f in lifetimes.m lifetimes-cxx.mm blocks.m blocks-cxx.mm patterns.m patterns-cxx.mm arc.m arc-cxx.mm cxx.mm statics.mm; do echo "run $f $opt -fobjc-arc"; done
    done
    echo "matches classes.m Base Shape NSObject --"
    echo "matches arc.m T NSObject -- -fobjc-arc"
    echo "matches metadata.m Foo P NSObject Callbacks -- -fobjc-arc"
    echo "simulator arc.m -fobjc-arc"
} > jobs.txt
xargs -P2 -I{} bash -ec '{}' < jobs.txt
echo "Objective-C class and ARC tests passed"
