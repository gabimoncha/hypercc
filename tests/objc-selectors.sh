#!/bin/bash
# Apple silicon with Xcode. Exercise unnamed selector pieces and nested generics.
set -euo pipefail
cc=${1:?pass the compiler executable}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export FTLC_NOCACHE=1 FTLC_VERIFY_IR=1
sdk=$(xcrun --sdk macosx --show-sdk-path)
sim=$(xcrun --sdk iphonesimulator --show-sdk-path)
cat > "$tmp/peer.h" <<'EOF'
#import <Foundation/Foundation.h>
@interface Peer : NSObject
- (int)add:(int)x :(int)y;
@end
EOF
cat > "$tmp/probe.m" <<'EOF'
#import "peer.h"
#import "peer.h"
int probe(Peer *p) {
    if (![p respondsToSelector:@selector(add::)]) return -1;
    return [p add:19 :23];
}
EOF
cat > "$tmp/main.m" <<'EOF'
#import "peer.h"
@implementation Peer
- (int)add:(int)x :(int)y { return x + y; }
@end
extern int probe(Peer *);
int main(void) {
    @autoreleasepool { return probe([Peer new]) != 42 || probe(nil) != -1; }
}
EOF
cat > "$tmp/sdk.mm" <<'EOF'
#import <UIKit/UIKit.h>
extern "C" int hasView(UIView *view) { return view != nil; }
EOF
for level in 0 3; do
    "$cc" --emit-macho=arm64-macos -isysroot "$sdk" "-O$level" "$tmp/probe.m" -o "$tmp/probe.o"
    xcrun --sdk macosx clang -isysroot "$sdk" -fobjc-arc "$tmp/main.m" "$tmp/probe.o" -framework Foundation -o "$tmp/run"
    "$tmp/run"
    "$cc" --emit-macho=arm64-ios-simulator -isysroot "$sim" "-O$level" "$tmp/sdk.mm" -o "$tmp/sdk.o"
    xcrun nm -gU "$tmp/sdk.o" | grep ' T _hasView$'
done
