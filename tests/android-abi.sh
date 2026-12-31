#!/usr/bin/env bash
# Run from the compiler repository root. Link both ABIs without a host C library.
set -euo pipefail
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
bin=$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin
cat > "$tmp/start.S" <<'EOF'
.global _start
_start:
#ifdef __aarch64__
    bl main
    mov x8, #93
    svc #0
#else
    call main
    mov %eax, %edi
    mov $60, %eax
    syscall
#endif
EOF
exports=()
for symbol in widen from_short from_byte from_half has forward_byte forward_half forward_word \
              get_callback invoke imports copied get_byte get_word invoke_byte invoke_word; do
    exports+=(--export="$symbol")
done
failed=0
for arch in x64 a64; do
    cc=build/hypercc-$arch-android
    triple=x86_64-linux-android24
    runner=()
    if [[ $arch == a64 ]]; then
        triple=aarch64-linux-android24
        if [[ -n ${QEMU_AARCH64:-} ]]; then runner=("$QEMU_AARCH64"); fi
    fi
    for level in 0 3; do
        "$cc" -j 1 -O"$level" --android-object "${exports[@]}" tests/android-abi.c -o "$tmp/abi.o"
        "$bin/$triple-clang" -O"$level" -Wall -Wextra -Werror -fno-stack-protector -nostdlib -static \
            "$tmp/start.S" tests/android-peer.c "$tmp/abi.o" -o "$tmp/probe"
        if [[ $arch == a64 && -z ${QEMU_AARCH64:-} ]]; then
            echo "SKIP AArch64 execution - set QEMU_AARCH64"
        elif "${runner[@]}" "$tmp/probe"; then
            echo "PASS $arch O$level Clang ABI and callback copies"
        else
            echo "FAIL $arch O$level Clang ABI and callback copies, mask $?"
            failed=1
        fi
    done
    reject() {
        local expected=$1 src=$2
        shift 2
        if "$cc" -j 1 --android-object --export=bad "$@" "$src" -o "$tmp/bad.o" 2>"$tmp/error" ||
           ! grep -Fq "$expected" "$tmp/error"; then
            echo "FAIL $arch expected $expected"
            cat "$tmp/error"
            failed=1
        fi
    }
    echo 'int bad(void) {return 1;}' > "$tmp/bad.cpp"
    reject 'Android requires C input' "$tmp/bad.cpp"
    cp "$tmp/bad.cpp" "$tmp/bad.c"
    reject 'Android requires C input' "$tmp/bad.c" -x c++
    reject 'Android requires C input' "$tmp/bad.c" "$tmp/bad.cpp"
    echo 'long double bad(void) {return 0;}' > "$tmp/bad.c"
    reject 'Android requires a fixed scalar C signature' "$tmp/bad.c"
    echo 'int bad(long double (*f)(void)) {return f() > 0;}' > "$tmp/bad.c"
    reject 'Android requires a fixed scalar C signature' "$tmp/bad.c"
    echo 'int bad(void *p) {return ((long double (*)(void))p)() > 0;}' > "$tmp/bad.c"
    reject 'Android requires a fixed scalar C signature' "$tmp/bad.c"
    echo 'struct R { int a; }; int bad(struct R (*f)(void)) {return f().a;}' > "$tmp/bad.c"
    reject 'Android requires a fixed scalar C signature' "$tmp/bad.c"
    echo 'int bad(int (*f)(long,long,long,long,long,long,long,long,short)) {return f(1,2,3,4,5,6,7,8,9);}' > "$tmp/bad.c"
    reject 'Android requires register arguments' "$tmp/bad.c"
    echo 'int bad(long a,long b,long c,long d,long e,long f,long g,long h,short s) {return s;}' > "$tmp/bad.c"
    reject 'Android requires register arguments' "$tmp/bad.c"
    if [[ $arch == a64 ]]; then
        echo 'int bad(void *p, void *e, void *d) {return __builtin_ftl_asm(26,0,p,e,d);}' > "$tmp/bad.c"
        reject 'Android does not support 16-byte compare-exchange' "$tmp/bad.c"
    fi
done
exit "$failed"
