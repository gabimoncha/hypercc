#!/bin/bash
# Usage: objc-exports.sh HYPERCC. An Objective-C object exports only its own
# definitions and shares the platform's variables with the rest of the program.
set -euo pipefail
hc=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT; cd "$work"
sdk=$(xcrun --sdk macosx --show-sdk-path)
cat > one.m <<'C'
#import <Foundation/Foundation.h>
#include <time.h>
#include <unistd.h>
int mine = 7; int zero; static int hidden = 3; extern int other;
int use(void) { return optind + (int)timezone + mine + hidden + other; }
C
cat > two.m <<'C'
#import <Foundation/Foundation.h>
#include <unistd.h>
int opterr = 5; int other = 1; char *optarg;
int two(void) { return opterr; }
C
cat > host.c <<'C'
#include <time.h>
#include <unistd.h>
int use(void); int two(void); extern int mine;
int main(void) {
    optind = 40, timezone = 100;
    if (use() != 151) return 1;
    optind = 41, mine = 8;
    return use() != 153 || two() != 5;
}
C
for opt in 0 3; do
    for f in one two; do
        FTLC_VERIFY_IR=1 "$hc" --cache=off --emit-macho=arm64-macos -isysroot "$sdk" -O$opt $f.m -o $f.o
        nm -gjU $f.o | sort | tr '\n' ' ' > $f.exports
    done
    [ "$(cat one.exports)" = "_mine _use _zero " ] || { echo "one.o exports: $(cat one.exports)" >&2; exit 1; }
    [ "$(cat two.exports)" = "_optarg _opterr _other _two " ] || { echo "two.o exports: $(cat two.exports)" >&2; exit 1; }
    xcrun clang -isysroot "$sdk" host.c one.o two.o -o host
    ./host || { echo "-O$opt: wrong variable values" >&2; exit 1; }
done
echo "Objective-C export tests passed"
