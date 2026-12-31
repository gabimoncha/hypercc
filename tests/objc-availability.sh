#!/bin/bash
# Apple silicon macOS and iOS SDK 17.4 or newer. No simulator runtime required.
set -euo pipefail
hc=${1:?pass hypercc}
work=$(mktemp -d "${TMPDIR:-/tmp}/objc-availability.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
export FTLC_NOCACHE=1 FTLC_VERIFY_IR=1
symbol() {
    local strength=$1 name=$2
    local prefix='(undefined) external '
    if [[ $strength == weak ]]; then prefix='(undefined) weak external '; fi
    grep -F "$prefix$name" "$work/nm" | awk -v sym="$name" '$NF == sym || $(NF-2) == sym {found=1} END {exit !found}' ||
        { echo "expected $strength $name"; cat "$work/nm"; exit 1; }
}

# Real SDK class, variable, direct call and address relocation.
cat > "$work/sdk.m" <<'EOF'
#import <UIKit/UIKit.h>
#ifdef __cplusplus
extern "C" {
#endif
int future(void) { if (@available(iOS 99, *)) return 12; return 0; }
id probe(int which) {
    if (@available(iOS 17.0, *))
        return which ? (id)[UIContentUnavailableConfiguration emptyConfiguration] : (id)UIFontTextStyleExtraLargeTitle;
    return nil;
}
int signals(int n) { if (@available(iOS 17.4, *)) return dispatch_allow_send_signals(n); return n; }
int (*address(void))(int) { if (@available(iOS 17.4, *)) return &dispatch_allow_send_signals; return 0; }
#ifdef __cplusplus
}
#endif
EOF
cp "$work/sdk.m" "$work/sdk.mm"
for platform in iphonesimulator iphoneos; do
    sdk=$(xcrun --sdk "$platform" --show-sdk-path)
    target=arm64-ios suffix='' image=00000040 build=IOS
    if [[ $platform == iphonesimulator ]]; then
        target+=-simulator suffix=-simulator image=00000060 build=IOSSIMULATOR
    fi
    for min in 16.0 17.0 17.4; do
        ui=strong dispatch=weak
        if [[ $min == 16.0 ]]; then ui=weak; fi
        if [[ $min == 17.4 ]]; then dispatch=strong; fi
        for mode in m:0 mm:3; do
            echo "$platform $min $mode"
            src="$work/sdk.${mode%:*}"
            flags=(-isysroot "$sdk" -fobjc-arc "-O${mode#*:}")
            clang=(xcrun clang -target "arm64-apple-ios$min$suffix" "${flags[@]}")
            "${clang[@]}" -c "$src" -o "$work/reference.o"
            "$hc" --cache=off -j2 "--emit-macho=$target" "-mios-version-min=$min" "${flags[@]}" "$src" -o "$work/test.o"
            "${clang[@]}" -dynamiclib "$work/test.o" -framework UIKit -framework Foundation -o "$work/test.dylib"
            for file in reference.o test.o test.dylib; do
                xcrun nm -m "$work/$file" > "$work/nm"
                symbol "$ui" "_OBJC_CLASS_\$_UIContentUnavailableConfiguration"
                symbol "$ui" _UIFontTextStyleExtraLargeTitle
                symbol "$dispatch" _dispatch_allow_send_signals
            done
            xcrun vtool -show-build "$work/test.o" > "$work/build"
            grep -q "platform $build$" "$work/build"
            grep -q "minos $min$" "$work/build"
            xcrun otool -s __DATA __objc_imageinfo "$work/test.o" > "$work/image"
            grep -q "00000000 $image" "$work/image"
            xcrun otool -rv "$work/test.o" > "$work/relocs"
            grep -q 'BR26.*__availability_version_check' "$work/relocs"
            grep -q 'BR26.*_dispatch_allow_send_signals' "$work/relocs"
            grep -q 'UNSIGND.*_dispatch_allow_send_signals' "$work/relocs"
        done
    done
done

# Isolate the platform constant from all other API calls and version checks.
echo 'int check(void) { if (@available(iOS 99, *)) return 1; return 0; }' > "$work/check.m"
sdk=$(xcrun --sdk iphonesimulator --show-sdk-path)
for level in 0 3; do
    "$hc" --emit-macho=arm64-ios-simulator -isysroot "$sdk" "-O$level" "$work/check.m" -o "$work/test.o"
    xcrun otool -tvV "$work/test.o" > "$work/asm"
    grep -Eq 'mov[[:space:]]+w[0-9]+, #0x2$' "$work/asm"
    grep -Eq 'mov[[:space:]]+w[0-9]+, #0x630000$' "$work/asm"
    if grep -Eq 'mov[[:space:]]+w[0-9]+, #0x7$' "$work/asm"; then exit 1; fi
done

# Link against the full library, then run that binary with and without the
# optional symbols. A strong reference would stop the second launch in dyld.
sdk=$(xcrun --sdk macosx --show-sdk-path)
cat > "$work/local.m" <<'EOF'
int local(void) {
    extern int optional(void) __attribute__((weak_import));
    extern int optionalData __attribute__((availability(macos,introduced=15.0)));
    return optional() + optionalData;
}
EOF
"$hc" --emit-macho=arm64-macos -isysroot "$sdk" -O3 "$work/local.m" -o "$work/local.o"
xcrun nm -m "$work/local.o" > "$work/nm"
symbol weak _optional
symbol weak _optionalData
mkdir "$work/new" "$work/old"
echo 'int anchor(void) { return 1; }' > "$work/old.m"
cat > "$work/new.m" <<'EOF'
#import "old.m"
#import <Foundation/Foundation.h>
int extra(void) { return 8; }
int dataValue = 2;
@interface OptionalClass : NSObject
+ (int)value;
@end
@implementation OptionalClass
+ (int)value { return 4; }
@end
EOF
for lib in new old; do
    xcrun clang -dynamiclib -install_name @executable_path/libExtra.dylib -framework Foundation \
        "$work/$lib.m" -o "$work/$lib/libExtra.dylib"
done
cat > "$work/client.mm" <<'EOF'
#import <Foundation/Foundation.h>
#if !__has_attribute(weak_import)
#error weak_import missing
#endif
__attribute__((availability(macos,introduced=12.2.1))) extern "C" int extra(void);
extern "C" int anchor(void) __attribute__((availability(ios,introduced=99.0)));
extern "C" int valueAlias __asm("_dataValue") __attribute__((weak_import));
__attribute__((weak_import))
@interface OptionalClass : NSObject
+ (int)value;
@end
extern "C" int main(void) {
    if (@available(macOS 99, *)) return 120;
    if (@available(macOS 12.2, *))
        return anchor() + (extra ? extra() : 0) + (&valueAlias ? valueAlias : 0) + [OptionalClass value];
    return 125;
}
EOF
for level in 0 3; do
    "$hc" --emit-macho=arm64-macos -mmacosx-version-min=12.2 -isysroot "$sdk" -fobjc-arc "-O$level" \
        "$work/client.mm" -o "$work/test.o"
    xcrun nm -m "$work/test.o" > "$work/nm"
    symbol strong _anchor
    symbol weak _extra
    symbol weak _dataValue
    symbol weak "_OBJC_CLASS_\$_OptionalClass"
    xcrun clang++ "$work/test.o" "$work/new/libExtra.dylib" -framework Foundation -o "$work/new/host$level"
    cp "$work/new/host$level" "$work/old/host$level"
    new=0 old=0
    "$work/new/host$level" || new=$?
    "$work/old/host$level" || old=$?
    [[ $new == 15 && $old == 1 ]]
    echo "macOS -O$level present=$new absent=$old"
done
echo 'Objective-C availability and weak imports passed'
