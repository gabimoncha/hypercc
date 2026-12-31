#!/usr/bin/env bash
# Run from the repository root with ANDROID_NDK_HOME set.
set -euo pipefail
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
bash tests/android-abi.sh
cat >"$tmp/host.c" <<'EOF'
typedef long (*Callback)(long, long);
extern Callback address(void);
extern int check(Callback);
static long diff(long a, long b) { return a - b; }
int main(void) { return !check(diff) || address()(5, 6) != 22; }
EOF
cat >"$tmp/start.S" <<'EOF'
.global _start, getpid
_start:
    bl main
    mov x8, #93
    svc #0
getpid:
    mov x8, #172
    svc #0
    ret
EOF
cat >"$tmp/import.c" <<'EOF'
extern int getpid(void);
typedef int (*Pid)(void);
Pid resolve(void) { return &getpid; }
EOF
for arch in x64 a64; do
    cc=build/hypercc-$arch-android
    for level in 0 3; do
        "$cc" -O"$level" --android-object --import=getpid --export=resolve "$tmp/import.c" -o "$tmp/import.o"
        readelf -Wr "$tmp/import.o" | grep -E '(R_AARCH64_ABS64|R_X86_64_64).*getpid'
        flags=(-O"$level" -j 1 --export=address --export=check tests/android.c)
        "$cc" -shared "${flags[@]}" -o "$tmp/libcheck.so"
        readelf -Wrd "$tmp/libcheck.so" > "$tmp/dynamic"
        grep -F 'Shared library: [libc.so]' "$tmp/dynamic"
        grep -E 'JUMP_SLOT.*getpid' "$tmp/dynamic"
        grep -q 'RELATIVE' "$tmp/dynamic"
        if grep -q TEXTREL "$tmp/dynamic"; then exit 1; fi
        if [[ $arch == x64 ]]; then
            "$cc" --android-object "${flags[@]}" -o "$tmp/check.o"
            gcc -Wl,-z,noexecstack "$tmp/host.c" "$tmp/check.o" -o "$tmp/host"
            "$tmp/host"
        elif [[ -n ${QEMU_AARCH64:-} ]]; then
            "$cc" --android-object "${flags[@]}" -o "$tmp/check.o"
            "$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android24-clang" \
                -nostdlib -static -fno-stack-protector "$tmp/start.S" "$tmp/host.c" "$tmp/check.o" -o "$tmp/arm"
            "$QEMU_AARCH64" "$tmp/arm"
        else
            echo "SKIP AArch64 smoke execution - set QEMU_AARCH64"
        fi
    done
    echo 'int hidden(void) {return 1;}' > "$tmp/bad.c"
    if "$cc" -shared -o "$tmp/bad.so" "$tmp/bad.c" 2>"$tmp/error"; then exit 1; fi
    grep -F 'at least one --export' "$tmp/error"
    echo 'int bad(int x, ...) {return x;}' > "$tmp/bad.c"
    if "$cc" -shared --export=bad -o "$tmp/bad.so" "$tmp/bad.c" 2>"$tmp/error"; then exit 1; fi
    grep -F 'numbers or pointers' "$tmp/error"
    echo 'extern int missing(void); int bad(void) {return missing();}' > "$tmp/bad.c"
    if "$cc" -shared --export=bad --import=missing -o "$tmp/bad.so" "$tmp/bad.c" 2>"$tmp/error"; then exit 1; fi
    grep -F 'undefined symbol: missing' "$tmp/error"
done
