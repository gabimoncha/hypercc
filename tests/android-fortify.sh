#!/usr/bin/env bash
# Run from the repository root with ANDROID_NDK_HOME set. On Linux, execute
# the static Bionic peers too (set QEMU_AARCH64 for the arm64 peer).
set -euo pipefail
ulimit -c 0
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
host=$(uname -s | tr '[:upper:]' '[:lower:]')
bin=$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/$host-x86_64/bin
tests=$(cd "$(dirname "$0")" && pwd)
cp "$tests/fortify-subobjects.h" "$tmp/"
cat >"$tmp/probe.c" <<'EOF'
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include "fortify-subobjects.h"
#ifdef __cplusplus
#include <cstring>
using std::memcpy;
extern "C"
#endif
int probe(int op, const char *src, size_t n) {
    if (op >= 9) return subobjects(op, src);
    struct { char first[4], rest[12]; } pair;
    char out[16] = {0};
    if (op == 1) {
        memcpy(out + 2, src, n);
        return out[2];
    }
    if (op == 2) {
        strcpy(pair.first, src);
        return pair.first[0];
    }
    if (op == 3) {
        char in[3] = {src[0], src[1], src[2]};
        strncpy(out, in, n);
        return out[0];
    }
    if (op == 4) return (int)read(-1, out, n);
    if (op == 5) return open(src, (int)n);
    if (op == 8) {
        char rows[2][8];
        if (__builtin_object_size(rows[0], 0) != 16 || __builtin_object_size(rows[0] + 2, 1) != 6) return -1;
        strcpy(rows[0], src);
        return rows[0][0];
    }
    if (op == 7) {
        memmove(out, src, n);
        memset(out, src[0], n);
        out[15] = 0;
        return (int)strlen(out) + (strchr(out, 'a') != 0)
            + (strrchr(out, 'a') != 0) + (memchr(out, 'a', n) != 0);
    }
    char *alias = out;
    memcpy(alias, src, n);
    return out[0];
}
EOF
cat >"$tmp/peer.c" <<'EOF'
#include <stdlib.h>
extern int probe(int, const char*, size_t);
int main(int argc, char **argv) {
    const char *s = "abcdefghijklmnopq";
    if (argc == 1)
        return probe(1, s, 14) != 'a' || probe(2, "abc", 0) != 'a'
            || probe(3, s, 3) != 'a' || probe(4, s, 16) != -1 || probe(6, s, 16) != 'a'
            || probe(7, s, 3) != 6 || probe(8, "abcdefg", 0) != 'a'
            || probe(9, "abc", 0) != 'a' || probe(10, "abc", 0) != 'a' || probe(12, "abc", 0) != 'a';
    int op = atoi(argv[1]);
    probe(op, op == 8 ? "abcdefgh" : op >= 9 ? "abcd" : s, op == 1 ? 15 : op == 3 ? 4 : 17);
    return 1;
}
EOF
for arch in ${FORTIFY_ARCHES:-x64 a64}; do
    case $arch in
        x64) cpu=x86_64; cc=${HYPERCC_X64_ANDROID:-build/hypercc-x64-android} ;;
        a64) cpu=aarch64; cc=${HYPERCC_A64_ANDROID:-build/hypercc-a64-android} ;;
        *) exit 2 ;;
    esac
    clang=$bin/$cpu-linux-android24-clang
    if "$cc" -j1 --cache=off --android-object --android-c-runtime --export-all-c -D_FORTIFY_SOURCE=2 \
        "$tests/fortify-late.c" -o "$tmp/late.o" 2>"$tmp/error"; then exit 1; fi
    grep -q "cannot define 'strlcpy' after a fortified call" "$tmp/error" || { cat "$tmp/error"; exit 1; }
    for lang in c c++; do
        native=(--android-object --android-c-runtime --export=probe)
        flags=(-x c -std=gnu17)
        if [[ $lang == c++ ]]; then
            native=(--abi=itanium -c)
            flags=(-x c++ -std=c++20 -fno-exceptions)
        fi
        hyper=("$cc" -j1 --cache=off "${native[@]}" "${flags[@]}")
        for level in 0 3; do
            args=(-D_FORTIFY_SOURCE=2 -O"$level" "$tmp/probe.c")
            "$clang" "${flags[@]}" -c "${args[@]}" -o "$tmp/clang.o"
            "${hyper[@]}" -D__ANDROID_API__=24 "${args[@]}" -o "$tmp/hyper.o" 2>"$tmp/log" || { cat "$tmp/log"; exit 1; }
            if grep 'has no effect' "$tmp/log"; then exit 1; fi
            for arm in clang hyper; do
                "$bin/llvm-nm" -u "$tmp/$arm.o" >"$tmp/imports"
                for sym in __memcpy_chk __strcpy_chk __strncpy_chk2 __read_chk __open_2 \
                           __memmove_chk __memset_chk __strlen_chk __strchr_chk __strrchr_chk __memchr_chk; do
                    grep -q " $sym$" "$tmp/imports" || { echo "$arm missing $sym"; cat "$tmp/imports"; exit 1; }
                done
                "$clang" -shared -Wl,--no-undefined "$tmp/$arm.o" -o "$tmp/probe.so"
                "$clang" -static "$tmp/peer.c" "$tmp/$arm.o" -o "$tmp/peer"
                if [[ $host == linux && ($arch == x64 || -n ${QEMU_AARCH64:-}) ]]; then
                    run=()
                    if [[ $arch == a64 ]]; then run=("$QEMU_AARCH64"); fi
                    "${run[@]}" "$tmp/peer"
                    for op in 1 2 3 4 6 8 9 10 12; do
                        if [[ $op == 6 && $level == 0 ]]; then continue; fi
                        status=0
                        "${run[@]}" "$tmp/peer" "$op" 2>"$tmp/abort" || status=$?
                        if [[ $status != 134 ]]; then echo "$arm missed overflow $op ($status)"; exit 1; fi
                    done
                else
                    echo "SKIP $arch Bionic execution on $host"
                fi
            done
            echo "PASS $arch $lang O$level checked imports and API 24 links"
        done
        names=(--android-object --android-c-runtime --export-all-c)
        if [[ $lang == c++ ]]; then names=(--abi=itanium -c); fi
        "$cc" -j1 --cache=off "${names[@]}" "${flags[@]}" -D_FORTIFY_SOURCE=2 "$tests/fortify-names.c" -o "$tmp/names.o"
        "$bin/llvm-nm" -g "$tmp/names.o" >"$tmp/names"
        grep -q ' T strlcpy$' "$tmp/names"
        grep -q ' U poll$' "$tmp/names"
        grep -q ' U send$' "$tmp/names"
        if grep -q '_chk$' "$tmp/names"; then exit 1; fi
        reject() {
            if "${hyper[@]}" "${@:2}" "$tmp/bad.c" -o "$tmp/bad.o" 2>"$tmp/log"; then
                echo "unexpected success: $*" >&2
                exit 1
            fi
            grep -q "$1" "$tmp/log" || { cat "$tmp/log"; exit 1; }
        }
        cat >"$tmp/bad.c" <<'EOF'
#include <stdio.h>
#ifdef __cplusplus
extern "C"
#endif
int probe(const char *s) { char out[8]; return snprintf(out, sizeof out, "%s", s); }
EOF
        "$clang" "${flags[@]}" -D_FORTIFY_SOURCE=2 -c "$tmp/bad.c" -o "$tmp/format.o"
        reject 'unsupported Android _FORTIFY_SOURCE call' -D _FORTIFY_SOURCE=2
        reject '_FORTIFY_SOURCE levels' -D_FORTIFY_SOURCE=3
        reject 'Android API 24+' -D_FORTIFY_SOURCE=2 -D__ANDROID_API__=23
        cat >"$tmp/bad.c" <<'EOF'
#include <sys/socket.h>
#ifdef __cplusplus
extern "C"
#endif
int probe(int fd) { return (int)send(fd, "abc", 3, 0); }
EOF
        reject "unsupported Android _FORTIFY_SOURCE call to 'send'" -D_FORTIFY_SOURCE=2
        cat >"$tmp/bad.c" <<'EOF'
#include <fcntl.h>
#ifdef __cplusplus
extern "C"
#endif
int probe(const char *s) { return open(s, O_CREAT); }
EOF
        if "$clang" "${flags[@]}" -D_FORTIFY_SOURCE=2 -c "$tmp/bad.c" -o "$tmp/open.o" 2>"$tmp/log"; then exit 1; fi
        grep -q 'missing mode' "$tmp/log"
        reject 'missing mode' -D_FORTIFY_SOURCE=2
        cat >"$tmp/off.c" <<'EOF'
#include <string.h>
#ifdef __cplusplus
extern "C"
#endif
int probe(const char *s, size_t n) { char out[8]; memcpy(out, s, n); return out[0]; }
EOF
        "${hyper[@]}" -D_FORTIFY_SOURCE=2 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 "$tmp/off.c" -o "$tmp/off.o"
        "$bin/llvm-nm" -u "$tmp/off.o" >"$tmp/imports"
        if grep -E '__(memcpy_chk|strcpy_chk|strncpy_chk2|read_chk|open_2)$' "$tmp/imports"; then exit 1; fi
    done
done
