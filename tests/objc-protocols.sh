#!/bin/bash
# Two separately compiled classes and a Clang caller share one protocol.
set -euo pipefail
hc=${1:?pass hypercc}
work=$(mktemp -d "${TMPDIR:-/tmp}/protocols.XXXXXX"); trap 'rm -rf "$work"' EXIT
src=tests/objc/protocols.m
for platform in macos ios-simulator; do
    if [[ $platform == macos ]]; then
        sdk=macosx target=arm64-apple-macos11
    else
        sdk=iphonesimulator target=arm64-apple-ios16.0-simulator
    fi
    root=$(xcrun --sdk "$sdk" --show-sdk-path)
    for opt in -O0 -O3; do
        echo "$platform $opt"
        for event in FirstEvent SecondEvent; do
            FTLC_VERIFY_IR=1 "$hc" --cache=off -j2 --emit-macho=arm64-"$platform" -isysroot "$root" \
                "$opt" -fobjc-arc -DEVENT="$event" "$src" -o "$work/$event.o"
        done
        xcrun --sdk "$sdk" clang -target "$target" "$opt" -fobjc-arc "$work/FirstEvent.o" "$work/SecondEvent.o" \
            "$src" -framework Foundation -Wl,-dead_strip,-fatal_warnings -o "$work/test"
        [[ $(xcrun nm -j "$work/test" | grep -Fxc "__OBJC_PROTOCOL_\$_SharedEvent") == 1 ]]
        if [[ $platform == macos ]]; then "$work/test"; fi
    done
done
echo "Objective-C protocol coalescing passed"
