#!/usr/bin/env bash
# x86-64 Linux, NDK r27b, hypercc built with HYPERCC_LIBCXX_LAYOUT=1.
set -euo pipefail
ulimit -c 0
root=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
bin=$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin
peer=$bin/x86_64-linux-android29-clang++
cc=$(realpath "${1:-$root/build/hypercc-x64-android}")
for level in 0 3; do
    "$peer" -std=c++20 -Wall -Wextra -O"$level" -c "$root/tests/libcxx-abi-peer.cpp" -o "$tmp/peer.o"
    "$bin/llvm-nm" -u "$tmp/peer.o" | awk '{print $NF}' | grep '^_ZN5hyper' | sort -u > "$tmp/mangled"
    test "$(wc -l < "$tmp/mangled")" -ge 20
    PATH="$tmp" FTLC_VERIFY_IR=1 "$cc" --abi=itanium -fno-exceptions -std=c++23 -j 1 -O"$level" -c \
        "$root/tests/libcxx-abi.cpp" -o "$tmp/hyper.o"
    # Interpose on allocation only to detect mismatched frees and leaked blocks.
    "$peer" -static -Wl,--threads=1,--wrap=malloc,--wrap=free "$tmp/peer.o" "$tmp/hyper.o" -o "$tmp/peer"
    timeout 40 "$tmp/peer"
    echo "PASS O$level $(wc -l < "$tmp/mangled") native C++ symbols"
done
