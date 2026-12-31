#!/usr/bin/env bash
# Apple silicon: bash tests/native-frames.sh build/hypercc apple
# Linux x86-64: bash tests/native-frames.sh build/hypercc-x64-android android
set -euo pipefail
ulimit -c 0
hc=$(cd "$(dirname "${1:?pass hypercc}")" && pwd)/$(basename "$1")
target=${2:?pass apple or android}
work=$(mktemp -d "${TMPDIR:-/tmp}/native-frames.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
cd "$work"
export FTLC_VERIFY_IR=1
case "$target" in
    apple) flags=(--emit-macho=arm64-macos); host=(xcrun clang++);;
    android) flags=(--android-object --import=visit); host=(c++ -rdynamic);;
    *) exit 2;;
esac
if [[ $target == apple ]]; then
    cat >standalone.c <<'EOF'
#if defined(__SSP__) || defined(__SSP_STRONG__) || defined(__SSP_ALL__)
#error standalone arm64 must not advertise ignored stack protection
#endif
int main(void) { return 0; }
EOF
    for option in -fstack-protector-strong -fhardened -funwind-tables -fasynchronous-unwind-tables; do
        "$hc" --cache=off -j1 -O0 "$option" standalone.c -o standalone 2>diagnostics
        ./standalone
        if [[ $option == -fstack* || $option == -fhardened ]]; then
            grep -q 'stack canaries are not implemented' diagnostics
        fi
    done
    cat >large.c <<'EOF'
int probe(int i) { volatile char b[70000]; b[i] = 1; return b[i/2]; }
EOF
    "$hc" --cache=off -j1 -O2 "${flags[@]}" --export=probe -fno-stack-protector large.c -o large.o
    xcrun objdump --macho --unwind-info large.o >large.frames
    grep -q 'compact encoding: *0x04' large.frames
    echo 'int probe(int); int main(void) { return probe(0) != 1; }' >large-host.c
    xcrun clang large-host.c large.o -o large
    ./large
    # Keep sixteen values live across a call with a stack argument. Check
    # that the over-aligned buffer, outgoing area and spills stay separate.
    cat >pressure.c <<'EOF'
extern int check(char *,long,long,long,long,long,long,long,long) __attribute__((import_name("check")));
long probe(volatile long *a) {
    char buffer[8] __attribute__((aligned(64)));
    buffer[0] = 3;
    long x0=a[0],x1=a[1],x2=a[2],x3=a[3],x4=a[4],x5=a[5],x6=a[6],x7=a[7];
    long x8=a[8],x9=a[9],x10=a[10],x11=a[11],x12=a[12],x13=a[13],x14=a[14],x15=a[15];
    long result=check(buffer,x0,x1,x2,x3,x4,x5,x6,x7);
    return result+x0+x1+x2+x3+x4+x5+x6+x7+x8+x9+x10+x11+x12+x13+x14+x15;
}
EOF
    cat >pressure-host.c <<'EOF'
#include <stdint.h>
extern long probe(volatile long *);
int check(char *buffer, long a,long b,long c,long d,long e,long f,long g,long h) {
    if ((uintptr_t)buffer % 64) return -1;
    return *buffer + a+b+c+d+e+f+g+h;
}
int main(void) {
    long a[16];
    for (int i=0;i<16;++i) a[i]=i+1;
    return probe(a) != 175;
}
EOF
    "$hc" --cache=off -j1 -O3 "${flags[@]}" --export=probe pressure.c -o pressure.o
    xcrun clang pressure-host.c pressure.o -o pressure
    ./pressure
fi
cat >layout.c <<'EOF'
extern int check(char *, void *, void *) __attribute__((import_name("check")));
struct Buffer { char b[8]; };
int probe(int x) {
#if defined(WRAPPED) || defined(NESTED)
#ifdef NESTED
    struct { union { struct Buffer inner; long scalar; } u; } object;
#define BUFFER object.u.inner.b
#else
    struct Buffer object;
#define BUFFER object.b
#endif
    int (*callback)(int) = 0;
    struct Buffer *pointer = 0;
    BUFFER[0] = x;
    return check(BUFFER, &callback, &pointer) + (callback != 0) + (pointer != 0);
#else
    char b[8] __attribute__((aligned(8)));
    volatile int v = x;
    long q = x;
    b[0] = 3;
    return check(b, (int *)&v, &q) + v + q;
#endif
}
EOF
check_layout() {
    local args=(--cache=off -j1 "$opt" --export=probe -fstack-protector -funwind-tables "$@" layout.c -o layout.o)
    if [[ $target == apple ]]; then
        "$hc" --emit-macho=arm64-macos "${args[@]}"
        xcrun otool -tv layout.o >layout.asm
        # The first argument is the array. Its upper end must meet the
        # FP-relative guard even when the frame needs alignment padding.
        local size guard buffer
        read -r size guard buffer < <(awk '
            /sub[[:space:]]+sp, sp, #/ { size = substr($NF, 2) }
            /stur[[:space:]]+x16, \[x29, #-/ { guard = substr($NF, 3, length($NF)-3) }
            /add[[:space:]]+x0, sp, #/ { print size, guard, substr($NF, 2); exit }
        ' layout.asm)
        (( size - guard == buffer + 8 ))
    else
        "$hc" --android-object --import=check "${args[@]}"
        if [[ $(uname -s) == Darwin ]]; then xcrun objdump -d layout.o >layout.asm
        else objdump -d layout.o >layout.asm; fi
        grep -Eq 'movq?[[:space:]]+%r11, *-0x8\(%rbp\)' layout.asm
        grep -Eq 'leaq?[[:space:]]+-0x10\(%rbp\), *%rdi' layout.asm
    fi
}
cat >frame.c <<'EOF'
#ifdef ALL
#if __SSP_ALL__ != 3 || defined(__SSP_STRONG__) || defined(__SSP__)
#error missing all protection
#endif
#elif defined(__SSP_ALL__)
#error unexpected all protection
#elif defined(STRONG)
#if __SSP_STRONG__ != 2
#error missing strong protection
#endif
#elif defined(REGULAR)
#if __SSP__ != 1
#error missing regular protection
#endif
#elif defined(__SSP__) || defined(__SSP_STRONG__)
#error unexpected protection
#endif
extern int visit(char *, int) __attribute__((import_name("visit")));
int guarded(int x) {
    char buffer[SIZE] __attribute__((aligned(8)));
    buffer[0] = 40;
    int y = visit(buffer, x);
    if (x == 0) return y + 2;
    return y - 2;
}
int leaf(int x) { return x + 1; }
EOF
cat >host.cpp <<'EOF'
#include <dlfcn.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <unwind.h>
extern "C" int guarded(int), leaf(int);
extern "C" void __stack_chk_fail() { _exit(73); }
#ifdef __APPLE__
extern "C" { uintptr_t __stack_chk_guard = 1234567; }
#else
extern "C" void *resolve();
extern "C" int inspect(int x) { throw x; }
#endif
static bool reachedMain;
static _Unwind_Reason_Code trace(_Unwind_Context *ctx, void *) {
    Dl_info info;
    if (dladdr((void *)_Unwind_GetIP(ctx), &info) && info.dli_sname &&
        !strcmp(info.dli_sname, "main")) reachedMain = true;
    return _URC_NO_REASON;
}
extern "C" int visit(char *p, int mode) {
    if (mode == 3) {
        // Change the test process's guard after the prologue. A mismatch
        // must reach our failure handler on the alternate return path.
#ifdef __APPLE__
        ++__stack_chk_guard;
#else
        asm volatile("xorq $1, %%fs:40" ::: "memory", "cc");
#endif
    } else if (mode == 2) throw 42;
    else _Unwind_Backtrace(trace, nullptr);
    return *p;
}
int main(int argc, char **) {
    if (argc > 1) { guarded(3); _exit(1); }
    if (leaf(41) != 42 || guarded(0) != 42 || !reachedMain || guarded(1) != 38) return 2;
    try { guarded(2); return 3; } catch (int x) { if (x != 42) return 4; }
#ifndef __APPLE__
    auto callback = reinterpret_cast<int (*)(int, ...)>(resolve());
    try { callback(20, 22); return 5; } catch (int x) { if (x != 42) return 6; }
#endif
}
EOF
cat >packed.c <<'EOF'
#include <stdarg.h>
extern int inspect(int);
static int packed(int x, ...) {
    va_list ap;
    va_start(ap, x);
    int v = va_arg(ap, int);
    va_end(ap);
    return inspect(x + v) + 1;
}
void *resolve(void) { return (void *)packed; }
EOF
cat >bridge.cpp <<'EOF'
extern "C" int visit(char *, int);
extern "C" int guarded(int x) {
    char buffer[48];
    buffer[0] = 40;
    return visit(buffer, x) + 2;
}
extern "C" int leaf(int x) { return x + 1; }
#ifdef ALL
extern "C" int early(int x) {
    if (!x) return 7;
    return visit(nullptr, x);
}
#endif
EOF
cat >caught.m <<'EOF'
#import <Foundation/Foundation.h>
extern int visit(char *, int);
int guarded(int x) {
    char buffer[48];
    buffer[0] = 40;
    @try { return visit(buffer, x); }
    @catch (id e) { return -1; }
}
EOF
inspect() {
    if [[ $target == apple ]]; then
        xcrun otool -rv frame.o >relocs
        xcrun objdump --macho --unwind-info frame.o >frames
    elif [[ $(uname -s) == Darwin ]]; then
        xcrun objdump -dr frame.o >relocs
        xcrun llvm-dwarfdump --eh-frame frame.o >frames
    else
        objdump -dr frame.o >relocs
        readelf -wf frame.o >frames
    fi
}
compile() {
    "$hc" --cache=off -j2 "$opt" "${flags[@]}" --export=guarded --export=leaf "$@" frame.c -o frame.o
    inspect
}
protected() {
    grep -q '__stack_chk_fail' relocs
    if [[ $target == apple ]]; then
        grep -q 'GOTLDP.*___stack_chk_guard' relocs
        grep -q 'compact encoding: *0x04' frames
        grep -q 'compact encoding: *0x02000000' frames
    else
        grep -q 'fs:0x28' relocs
        grep -q 'R_X86_64_PLT32.*__stack_chk_fail' relocs
        grep -q 'FDE cie=' frames
        grep -qi 'DW_CFA_def_cfa: .*rbp' frames
    fi
}
check_all() {
    # Check each symbol separately. A fast exit before the prologue would
    # return without reading the guard or reaching the failure branch.
    awk -v sym="<$1>:" '
        /<[^>]+>:/ { active = ($NF == sym) }
        active && /fs:0x28/ { ++reads }
        active && /R_X86_64_PLT32.*__stack_chk_fail/ { ++checks }
        active && /[[:space:]]retq?([[:space:]]|$)/ && ++returns > checks { bad = 1 }
        END { exit bad || !returns || reads < returns + 1 }
    ' relocs
}
run_frames() {
    "${host[@]}" -std=c++17 -fno-stack-protector host.cpp frame.o "${extra[@]}" -o run
    ./run
    rc=0
    ./run mismatch || rc=$?
    test "$rc" = 73
}
for opt in -O0 -O3; do
    check_layout
    check_layout -DWRAPPED
    check_layout -DNESTED
    extra=()
    bridge=(--cache=off -j2 "$opt" --abi=itanium -c -std=c++20 -fno-exceptions)
    if [[ $target == apple ]]; then
        compile -DSIZE=48 -DREGULAR
        protected
        "$hc" --cache=off -j2 "$opt" --emit-macho=arm64-macos -isysroot "$(xcrun --show-sdk-path)" \
            -fobjc-arc -fstack-protector-strong -funwind-tables caught.m -o frame.o
        inspect
        grep -q '___stack_chk_fail' relocs
        grep -q '___objc_personality_v0' frames
        grep -q 'LSDA:.*GCC_except_table' frames
        bridge+=(--emit-macho=arm64-ios-simulator)
    else
        "$hc" --cache=off -j2 "$opt" --android-object --android-c-runtime --export=resolve --import=inspect \
            -funwind-tables -fstack-protector-strong packed.c -o packed.o
        extra=(packed.o -ldl)
        bridge+=(-fstack-protector-strong -funwind-tables)
        "$hc" "${bridge[@]}" -DALL -fstack-protector-all bridge.cpp -o frame.o
        inspect
        protected
        check_all leaf
        check_all early
    fi
    "$hc" "${bridge[@]}" bridge.cpp -o frame.o
    inspect
    protected
    compile -DSIZE=48 -DREGULAR -fstack-protector -funwind-tables
    protected
    compile -DSIZE=4 -DREGULAR -fstack-protector -funwind-tables
    if grep -q '__stack_chk_fail' relocs; then exit 7; fi
    compile -DSIZE=48 -fstack-protector-all -fno-stack-protector -funwind-tables -fno-unwind-tables
    if grep -q '__stack_chk_' relocs || grep -Eq 'compact encoding:|FDE cie=' frames; then exit 8; fi
    compile -DSIZE=4 -DSTRONG -fno-stack-protector -fstack-protector-strong -funwind-tables
    protected
    if [[ $target == android ]]; then
        if [[ $(uname -s) != Darwin ]]; then run_frames; fi
        compile -DSIZE=4 -DALL -fstack-protector-strong -fstack-protector-all -funwind-tables
        protected
        check_all leaf
    fi
    if [[ $target == android && $(uname -s) == Darwin ]]; then
        xcrun llvm-dwarfdump --eh-frame packed.o >packed.frames
        grep -q 'RIP=\[CFA-48\]' packed.frames
        echo "PASS $target $opt objects only (execution requires x86-64 Linux)"
        continue
    fi
    run_frames
    echo "PASS $target $opt stack guard, failure, backtrace and throw"
done
reject() {
    if "$hc" --cache=off -j2 "$@" --export=guarded -DSIZE=48 frame.c -o bad.o >out 2>&1; then exit 9; fi
    grep -Eq 'error: .*unsupported|error: .*not an option' out
}
reject "${flags[@]}" -fasynchronous-unwind-tables
reject "${flags[@]}" -fstack-protector-unknown
if [[ $target == android ]]; then
    reject -shared --import=visit -fstack-protector-all
else
    reject "${flags[@]}" -fstack-protector-all
fi
