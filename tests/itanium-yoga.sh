#!/usr/bin/env bash
# x86-64 Linux, NDK r27b. Build the Android compiler with HYPERCC_LIBCXX_LAYOUT=1.
# Usage: bash tests/itanium-yoga.sh path/to/hypercc [path/to/ReactCommon/yoga]
set -euo pipefail
ulimit -c 0
export LC_ALL=C FTLC_NOCACHE=1
tests=$(cd "$(dirname "$0")" && pwd)
cc=$(realpath "${1:-$tests/../build/hypercc-x64-android}")
bin=$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin
cxx=$bin/x86_64-linux-android29-clang++
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/other" "$tmp/empty"
rev=0f877866216658643d47a634da265986b6790916
if [[ $# -ge 2 ]]; then
    yoga=$(realpath "$2")
else
    curl -fsSL "https://codeload.github.com/react/react-native/tar.gz/$rev" |
        tar -xz --strip-components=4 -C "$tmp" --wildcards '*/packages/react-native/ReactCommon/yoga/*'
    yoga=$tmp/yoga
fi
node=$yoga/yoga/node/Node.cpp
echo "11958bfae484b8da3e353de09e063e5d09ca10ad2296400d3dfa2220ad5e7f0f  $node" | sha256sum -c -
flags=(-std=c++23 -I"$yoga")
export yoga cxx tmp
other() {
    local f=${1#"$yoga"/yoga/}
    "$cxx" -std=c++23 -O2 -I"$yoga" -c "$1" -o "$tmp/other/${f//\//_}.o"
}
export -f other
find "$yoga/yoga" -name '*.cpp' ! -path "$node" -print0 | xargs -0 -P 4 -n 1 bash -c 'other "$1"' _
for p in peer tree; do
    "$cxx" "${flags[@]}" -O2 -c "$tests/itanium-yoga-$p.cpp" -o "$tmp/$p.o"
done
"$cxx" "${flags[@]}" -O2 -DTEST_ANDROID_LOG -c "$tests/itanium-yoga-peer.cpp" -o "$tmp/log-peer.o"
symbols() { "$bin/llvm-nm" -g "$1" | awk '$2=="T" {print $3}' | sort; }
run() {
    local peer=$1
    shift
    "$cxx" -static -Wl,--threads=1 "$tmp/$peer.o" "$@" "$tmp"/other/*.o -o "$tmp/run"
    timeout 30 "$tmp/run"
}
# First isolate the unchanged definitions. The complement contains none of them.
sed -n '1,18p;151,177p;216,225p;520p' "$node" > "$tmp/selected.cpp"
sed '151,177d;216,225d' "$node" > "$tmp/rest.cpp"
"$cxx" "${flags[@]}" -O2 -c "$tmp/rest.cpp" -o "$tmp/rest.o"
for level in 0 3; do
    opts=("${flags[@]}" -O"$level" -fno-exceptions -c)
    native() { PATH="$tmp/empty" FTLC_VERIFY_IR=1 "$cc" --abi=itanium -j 1 "${opts[@]}" "$@"; }
    native -fvisibility=hidden "$yoga/yoga/YGValue.cpp" -o "$tmp/value.o"
    "$bin/llvm-nm" -g "$tmp/value.o" | awk '$2 == "R" && $3 ~ /^YGValue/ { print $3 }' | sort > "$tmp/constants"
    diff -u <(printf '%s\n' YGValueAuto YGValueUndefined YGValueZero) "$tmp/constants"
    "$cxx" "${opts[@]}" "$node" -o "$tmp/reference.o"
    symbols "$tmp/reference.o" > "$tmp/all"
    test "$(wc -l < "$tmp/all")" = 45
    grep -E 'Node(11setChildren|12replaceChild)' "$tmp/all" > "$tmp/subset"
    test "$(wc -l < "$tmp/subset")" = 3
    native "$tmp/selected.cpp" -o "$tmp/selected.o"
    diff -u "$tmp/subset" <(symbols "$tmp/selected.o")
    run peer "$tmp/selected.o" "$tmp/rest.o"
    # Full run. Neither the Clang reference nor the extracted sources enter this link.
    native "$node" -o "$tmp/node.o"
    diff -u "$tmp/all" <(symbols "$tmp/node.o")
    readelf -hWS "$tmp/node.o" > "$tmp/elf"
    grep -Eq 'Type: +REL' "$tmp/elf"
    if grep -Fq .ftlc.tu "$tmp/elf"; then exit 1; fi
    for p in peer tree; do
        run "$p" "$tmp/reference.o" > "$tmp/expected"
        run "$p" "$tmp/node.o" > "$tmp/actual"
        diff -u "$tmp/expected" "$tmp/actual"
        cat "$tmp/actual"
    done
    grep -Fq 'layout hash e74e59e59899f51e clones 1 measured 370 dirtied 60' "$tmp/actual"
    echo "PASS O$level all 45 strong Node.cpp symbols and both Bionic peers"
    # Keep Clang's variadic Log.cpp entry and Clang's Node.cpp. Replace
    # each side of the Config calls alone, then all three files together.
    opts=("${flags[@]}" -O"$level" -fexceptions -c --require-sysv-va-list)
    mixed=()
    for file in YGNodeLayout.cpp config/Config.cpp YGConfig.cpp; do
        obj=${file//\//_}.o
        native "$yoga/yoga/$file" -o "$tmp/$obj"
        diff -u <(symbols "$tmp/other/$obj") <(symbols "$tmp/$obj")
        mv "$tmp/other/$obj" "$tmp/ref-$obj"
        run peer "$tmp/reference.o" "$tmp/$obj"
        mv "$tmp/ref-$obj" "$tmp/other/$obj"
        mixed+=("$obj")
    done
    for obj in "${mixed[@]}"; do mv "$tmp/other/$obj" "$tmp/ref-$obj"; done
    combo=("$tmp/reference.o" "$tmp/YGNodeLayout.cpp.o" "$tmp/config_Config.cpp.o" "$tmp/YGConfig.cpp.o")
    run peer "${combo[@]}"
    # Clang now calls the native variadic entry, both the custom logger
    # and the default captureless lambda terminate at Clang va_list readers.
    sysinc=$bin/../sysroot/usr/include
    native -DANDROID -D__ANDROID_API__=29 -idirafter "$sysinc/x86_64-linux-android" -idirafter "$sysinc" \
        "$yoga/yoga/debug/Log.cpp" -o "$tmp/log.o"
    diff -u <(symbols "$tmp/other/debug_Log.cpp.o") <(symbols "$tmp/log.o")
    mv "$tmp/other/debug_Log.cpp.o" "$tmp/ref-log.o"
    run log-peer "${combo[@]}" "$tmp/log.o"
    mv "$tmp/ref-log.o" "$tmp/other/debug_Log.cpp.o"
    for obj in "${mixed[@]}"; do mv "$tmp/ref-$obj" "$tmp/other/$obj"; done
    echo "PASS O$level Clang logger, Config ABI and 36 resolved Yoga edge reads"
done
