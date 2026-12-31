#!/bin/bash
# Usage: objc-exports.sh HYPERCC. An Objective-C object exports only its own
# definitions and shares the platform's variables with the rest of the program.
set -euo pipefail
hc=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT; cd "$work"
sdk=$(xcrun --sdk macosx --show-sdk-path)
sim=$(xcrun --sdk iphonesimulator --show-sdk-path)
cat > ivars.m <<'EOF'
#import <objc/objc.h>
__attribute__((objc_root_class))
@interface IvarProbe {
    int interfaceDefault;
    @private int interfacePrivate;
    @public int interfacePublic;
    @package int interfacePackage;
    @protected int interfaceProtected;
}
@property(nonatomic) int value;
@end
@interface IvarProbe () {
    int extensionDefault;
    @public int extensionPublic;
    @protected int extensionProtected;
}
@end
@implementation IvarProbe {
    int _contentView, _wrapperView;
    @protected int implementationProtected;
    @private int implementationPrivate;
    @public int implementationPublic;
}
@end
EOF
cp ivars.m ivars.mm
ivar_visibility() {
    # nm -g alone includes both external and private external offsets.
    xcrun nm -gmU "$1" | awk '/_OBJC_IVAR_\$_IvarProbe\./ {print $NF, /private external/ ? "private" : "external"}' | LC_ALL=C sort
}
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
    for src in ivars.m ivars.mm; do
        xcrun --sdk iphonesimulator clang -target arm64-apple-ios16.4-simulator -fobjc-arc -O"$opt" -c "$src" -o clang.o
        FTLC_VERIFY_IR=1 "$hc" --cache=off --emit-macho=arm64-ios-simulator -mios-simulator-version-min=16.4 \
            -isysroot "$sim" -fobjc-arc -O"$opt" "$src" -o hyper.o
        ivar_visibility clang.o > clang.ivars
        ivar_visibility hyper.o > hyper.ivars
        test "$(wc -l < clang.ivars)" -eq 14
        diff -u clang.ivars hyper.ivars
    done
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
