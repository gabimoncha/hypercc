#!/usr/bin/env bash
# Linux x86-64 host with the NDK and qemu-aarch64. No Android device required.
set -euo pipefail
ulimit -c 0
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
bin=$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin
for arch in x64 a64; do
    cc=build/hypercc-$arch-android
    cpu=x86_64
    run=()
    if [[ $arch == a64 ]]; then
        cpu=aarch64
        run=("${QEMU_AARCH64:-qemu-aarch64}")
    fi
    flags=(--android-cxx -std=c++23 -j 1)
    reject() {
        echo "$1" > "$tmp/bad.cpp"
        if "$cc" "${flags[@]}" --android-object --export=bad "$tmp/bad.cpp" -o "$tmp/bad.o" 2>"$tmp/error"; then
            echo "unexpected success: $1" >&2
            exit 1
        fi
        grep -F "$2" "$tmp/error" >/dev/null || { cat "$tmp/error"; exit 1; }
    }
    reject 'int bad() noexcept { return 1; }' 'extern "C" noexcept'
    reject 'extern "C" int bad() { throw 1; }' 'extern "C" noexcept'
    reject 'extern "C" int f() noexcept __attribute__((import_name("f"))); extern "C" int bad() noexcept { return f(); }' 'private runtime imports'
    reject 'extern "C" int bad(int (*fn)()) noexcept { return fn(); }' 'flat C signature'
    reject 'struct S {}; extern "C" int bad(S*) noexcept { return 1; }' 'flat C signature'
    reject 'extern "C" long double bad() noexcept { return 1; }' 'flat C signature'
    reject 'thread_local int v; extern "C" int bad() noexcept { return ++v; }' 'TLS'
    reject 'int init(){ return 1; } int n=init(); extern "C" int bad() noexcept { return n; }' 'dynamic global'
    for level in 0 3; do
        args=("${flags[@]}" -O"$level" --export=exercise --export=finish --export=escape
              --export=prepare --export=churn --export=collect --export=aligned --export=aliases tests/android-cxx.cpp)
        "$cc" "${args[@]}" -shared -o "$tmp/libisolated.so"
        test "$(nm -D --defined-only "$tmp/libisolated.so" | awk '{print $3}' | LC_ALL=C sort | paste -sd, -)" = aliases,aligned,churn,collect,escape,exercise,finish,prepare
        "$cc" "${args[@]}" --android-object -o "$tmp/isolated.o"
        "$bin/$cpu-linux-android29-clang" -Wall -Wextra -Werror -static -Wl,--wrap=free -O"$level" \
            tests/android-cxx-peer.c "$tmp/isolated.o" -o "$tmp/peer"
        timeout 30 "${run[@]}" "$tmp/peer"
        "${run[@]}" "$tmp/peer" alias
        "${run[@]}" "$tmp/peer" alignment
        status=0
        "${run[@]}" "$tmp/peer" escape 2>"$tmp/abort" || status=$?
        test "$status" = 134
        echo "PASS $arch O$level host threads, ownership, alignment, aliases, exceptions and atomics"
    done
done
