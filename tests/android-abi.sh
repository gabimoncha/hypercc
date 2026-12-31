#!/usr/bin/env bash
# Run from the repository root. The ABI peer is freestanding and the C
# runtime peer uses static Bionic.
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
cat > "$tmp/layout.h" <<'EOF'
#include <pthread.h>
#include <stddef.h>
#include <time.h>
_Static_assert(sizeof(pthread_t) == 8 && sizeof(time_t) == 8, "LP64 handles and time");
_Static_assert(sizeof(struct tm) == 56 && offsetof(struct tm, tm_gmtoff) == 40 &&
               offsetof(struct tm, tm_zone) == 48, "LP64 calendar layout");
EOF
cat > "$tmp/runtime.c" <<'EOF'
#include "layout.h"
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
typedef void (*Slot)(void);
static int sum(int first, ...) {
    va_list ap;
    va_start(ap, first);
    int total = first + va_arg(ap, int);
    va_end(ap);
    return total;
}
static Slot table[] = {(Slot)sum, (Slot)fcntl, (Slot)close, (Slot)pthread_create};
typedef int (*Create)(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
static void *worker(void *p) { ++*(int *)p; return p; }
static void finished(void) { write(1, "delivered\n", 10); }
static char zone[] = "TZ=GMT-3";
int process(int index, int (*check)(const char *)) {
    pthread_t thread;
    pthread_attr_t attr = {0};
    int calls = 0;
    void *result = 0;
    Create create = (Create)table[index + 3];
    if (pthread_create(&thread, &attr, worker, &calls) != EINVAL ||
        create(&thread, &attr, worker, &calls) != EINVAL) return 4;
    if (pthread_create(&thread, 0, worker, &calls) || pthread_join(thread, &result) ||
        result != &calls || calls != 1) return 5;
    if (create(&thread, 0, worker, &calls) || pthread_join(thread, &result) ||
        result != &calls || calls != 2) return 6;

    if (setenv("TZ", "UTC0", 1) || !check("UTC0") || putenv(zone) ||
        !check("GMT-3") || !getenv("TZ") || strcmp(getenv("TZ"), "GMT-3")) return 7;
    tzset();
    time_t epoch = 0;
    struct tm t;
    char text[32];
    if (!localtime_r(&epoch, &t) || t.tm_hour != 3 || t.tm_gmtoff != 10800 ||
        !strftime(text, sizeof text, "%z", &t) || strcmp(text, "+0300") ||
        mktime(&t) != epoch || localtime(&epoch)->tm_hour != 3) return 8;
    if (unsetenv("TZ") || getenv("TZ") || !check(0)) return 9;
    if (dlopen("libc.so", RTLD_NOW)) return 10;
    const char *why = dlerror();
    if (!why || !strstr(why, "does not support dynamic loading on Android") || dlerror()) return 11;
    return atexit(finished) ? 12 : 0;
}
static int forks[3];
static void before(void) { ++forks[0]; }
static void parent(void) { ++forks[1]; }
static void child(void) { ++forks[2]; }
static void leaving(void) { write(1, "quick\n", 6); }
// Bionic must see each registration and run the handlers itself.
int handlers(void) { return pthread_atfork(before, parent, child) || at_quick_exit(leaving) || clearenv(); }
int forked(int in_child) { return forks[0] != 1 || forks[1] != !in_child || forks[2] != in_child; }
int exercise(int index) {
    int (*add)(int, ...) = (int (*)(int, ...))table[index];
    int (*control)(int, int, ...) = (int (*)(int, int, ...))table[index + 1];
    int (*release)(int) = (int (*)(int))table[index + 2];
    if (add(19, 23) != 42) return 1;
    int fd = open("/dev/null", O_RDONLY, 0);
    if (fd < 0 || control(fd, F_GETFD, 0) < 0 || release(fd)) return 2;
    errno = 0;
    if (release(-1) != -1 || errno != EBADF) return 3;
    errno = 0;
    return control(-1, F_GETFD, 0) != -1 || errno != EBADF;
}
EOF
cat > "$tmp/runtime-peer.c" <<'EOF'
#include "layout.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
extern int exercise(int);
extern int process(int, int (*)(const char *));
extern int handlers(void), forked(int);
static int check(const char *expected) {
    const char *value = getenv("TZ");
    return expected ? value && !strcmp(value, expected) : !value;
}
int main(void) {
    int rc = exercise(0);
    if (rc || errno != EBADF) return rc ? rc : 3;
    if (setenv("ANDROID_C_TEST", "1", 1) || handlers() || getenv("ANDROID_C_TEST")) return 20;
    pid_t pid = fork();
    if (!pid) {
        if (forked(1)) _exit(21);
        quick_exit(0);
    }
    int status;
    if (pid < 0 || waitpid(pid, &status, 0) != pid || status || forked(0)) return 22;
    return process(0, check);
}
EOF
exports=()
for symbol in widen from_short from_byte from_half has forward_byte forward_half forward_word \
              get_callback invoke imports copied get_byte get_word invoke_byte invoke_word stack_word dispatch_wide; do
    exports+=(--export="$symbol")
done
failed=0
for arch in x64 a64; do
    cc=build/hypercc-$arch-android
    triple=x86_64-linux-android24
    runner=()
    if [[ $arch == a64 ]]; then
        triple=aarch64-linux-android24
        if [[ -n ${QEMU_AARCH64:-} ]] && command -v "$QEMU_AARCH64" >/dev/null; then
            runner=("$QEMU_AARCH64")
        fi
    fi
    for level in 0 3; do
        "$cc" -j 1 -O"$level" --android-object "${exports[@]}" tests/android-abi.c -o "$tmp/abi.o"
        "$bin/$triple-clang" -O"$level" -Wall -Wextra -Werror -fno-stack-protector -nostdlib -static \
            "$tmp/start.S" tests/android-peer.c "$tmp/abi.o" -o "$tmp/probe"
        if [[ $arch == a64 && ${#runner[@]} == 0 ]]; then
            echo "SKIP AArch64 execution - set QEMU_AARCH64"
        elif "${runner[@]}" "$tmp/probe"; then
            echo "PASS $arch O$level Clang ABI and callback copies"
        else
            echo "FAIL $arch O$level Clang ABI and callback copies, mask $?"
            failed=1
        fi
    done
    for level in 0 3; do
        "$cc" -j 1 -O"$level" --android-object --android-c-runtime --export=exercise --export=process \
            --export=handlers --export=forked \
            "$tmp/runtime.c" -o "$tmp/runtime.o"
        nm -u "$tmp/runtime.o" > "$tmp/imports"
        for name in pthread_create pthread_join atexit getenv setenv putenv unsetenv tzset localtime localtime_r mktime strftime \
                    clearenv pthread_atfork at_quick_exit; do
            grep -q " U $name$" "$tmp/imports" || { echo "FAIL $arch O$level missing Bionic import $name"; exit 1; }
        done
        "$bin/${triple%24}29-clang" -static -O"$level" -Wall -Wextra -Werror \
            "$tmp/runtime-peer.c" "$tmp/runtime.o" -o "$tmp/runtime"
        if [[ $arch == a64 && ${#runner[@]} == 0 ]]; then
            echo "SKIP $arch O$level static Bionic runtime execution - set QEMU_AARCH64"
            continue
        fi
        timeout 30 "${runner[@]}" "$tmp/runtime" > "$tmp/output"
        test "$(cat "$tmp/output")" = "$(printf 'quick\ndelivered')"
        echo "PASS $arch O$level private variadics, errno, threads, environment, time, loader and exit handlers"
        "$cc" -j 1 -O"$level" --android-object --android-c-runtime --export=get --export=self \
            --export=host_print --export=host_real --export=nine \
            --export=aggregate --export=pointer_reads tests/android-variadic.c -o "$tmp/variadic.o"
        "$bin/${triple%24}29-clang" -static -O2 -Wall -Wextra -Werror \
            tests/android-variadic-peer.c "$tmp/variadic.o" -o "$tmp/variadic"
        "${runner[@]}" "$tmp/variadic"
        echo "PASS $arch O$level variadic addresses called from and replaced by native code"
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
    echo 'int bad(int (*f)(int,...)) {return f(1,2);}' > "$tmp/bad.c"
    reject 'Android requires a fixed scalar C signature' "$tmp/bad.c" --android-c-runtime
    echo 'int bad(int a, ...) {return a;}' > "$tmp/bad.c"
    reject 'Android requires a fixed scalar C signature' "$tmp/bad.c" --android-c-runtime
    echo '_Thread_local int n; int bad(void) {return ++n;}' > "$tmp/bad.c"
    reject 'unsupported Android C TLS' "$tmp/bad.c" --android-c-runtime
    # These would act on hypercc's own thread records and report success.
    for call in 'pthread_cancel(pthread_self())' 'pthread_cancel(t)' 'pthread_tryjoin_np(t, 0)' \
                'pthread_key_create(&k, 0)' 'pthread_key_delete(k)' 'pthread_setattr_default_np(&a)' \
                'tss_create(&k, 0)' '(tss_delete(k), 0)'; do
        printf '#define _GNU_SOURCE\n#include <pthread.h>\n#include <threads.h>\npthread_t t; pthread_key_t k; pthread_attr_t a;\nint bad(void) {return %s;}\n' "$call" > "$tmp/bad.c"
        reject 'unsupported Android C' "$tmp/bad.c" --android-c-runtime
    done
    for name in timezone daylight tzname environ; do
        printf '#include <time.h>\n#include <unistd.h>\nvoid *bad(void) {return &%s;}\n' "$name" > "$tmp/bad.c"
        reject "unsupported Android C runtime global '$name'" "$tmp/bad.c" --android-c-runtime
        printf '#include <time.h>\n#include <unistd.h>\nlong bad(void) {return (long)%s;}\n' "$name" > "$tmp/bad.c"
        reject "unsupported Android C runtime global '$name'" "$tmp/bad.c" --android-c-runtime -O3
    done
    for name in pthread_create mktime setenv atexit clearenv pthread_atfork at_quick_exit; do
        printf 'extern int %s(int); int bad(void) {return %s(1);}\n' "$name" "$name" > "$tmp/bad.c"
        reject "incompatible Android C runtime prototype for '$name'" "$tmp/bad.c" --android-c-runtime
    done
    echo 'extern int wrong(void) __attribute__((import_name("mktime"))); int bad(void) {return wrong();}' > "$tmp/bad.c"
    reject "incompatible Android C runtime prototype for 'mktime'" "$tmp/bad.c" --android-c-runtime
    echo 'extern int bypass(void) __attribute__((import_name("pthread_create"))); int bad(void) {return bypass();}' > "$tmp/bad.c"
    reject 'use the Android C runtime pthread_create wrapper' "$tmp/bad.c" --android-c-runtime
done
exit "$failed"
