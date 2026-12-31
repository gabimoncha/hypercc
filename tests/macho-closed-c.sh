#!/bin/bash
set -euo pipefail
cc=${1:?usage: bash tests/macho-closed-c.sh /path/to/hypercc}
tmp=$(mktemp -d "${TMPDIR:-/tmp}/closed-c.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
export FTLC_NOCACHE=1 FTLC_VERIFY_IR=1
cat > "$tmp/module.c" <<'EOF'
#include <errno.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

typedef void (*op)(void);
static int plus(int n) { return n + 3; }
static op volatile table[] = {(op)close, (op)plus, (op)fcntl, (op)fstat};
static void *volatile math_fn = (void *)sqrt;
static void *worker(void *data) {
    errno = 0;
    if (((int (*)(int))table[0])(-1) != -1 || errno != EBADF) return 0;
    *(int *)data = ((int (*)(int))table[1])(*(int *)data);
    return data;
}
int check(const char *path, int value) {
    if (value == -1) {
        op volatile sentinel = (op)-1;
        sentinel();
        return 9;
    }
    int fd = open(path, O_CREAT | O_EXCL | O_RDWR, 0600);
    if (fd < 0 || write(fd, "abc", 3) != 3) return 1;
    struct stat s;
    if (((int (*)(int, struct stat *))table[3])(fd, &s) || s.st_size != 3) return 2;
    if (((int (*)(int, int, ...))table[2])(fd, F_SETFD, FD_CLOEXEC)) return 3;
    if (fcntl(fd, F_GETFD, 0) != FD_CLOEXEC || ((int (*)(int))table[0])(fd)) return 4;
    if (unlink(path) || ((double (*)(double))math_fn)(value) != 7) return 5;
    pthread_t thread;
    void *result = 0;
    errno = ENOENT;
    if (pthread_create(&thread, 0, worker, &value) || pthread_join(thread, &result)) return 6;
    if (result != &value || value != 52 || errno != ENOENT) return 7;
    if (dlerror() || dlopen(0, RTLD_NOW) || !dlerror() || dlerror()) return 8;
    // Darwin allocation failures must reach the module's errno slot.
    // Use a runtime size so the optimizer cannot fold the calls away.
    volatile size_t huge = (size_t)-1;
    errno = ENOENT;
    if (malloc(huge) || errno != ENOMEM) return 10;
    errno = ENOENT;
    if (calloc(2, huge) || errno != ENOMEM) return 11;
    errno = ENOENT;
    char *p = malloc(16);
    if (!p || errno != ENOENT) return 12;
    p[0] = 37;
    if (realloc(p, huge) || errno != ENOMEM || p[0] != 37) return 13;
    free(p);
    errno = ENOENT;
    if (aligned_alloc(32, huge) || errno != ENOMEM) return 14;
    if (aligned_alloc(3, 32) || errno != EINVAL) return 15;
    return 0;
}
EOF
cat > "$tmp/host.c" <<'EOF'
#include <signal.h>
#include <unistd.h>
int check(const char *, int);
static void trapped(int sig) { _exit(sig == SIGTRAP || sig == SIGILL ? 0 : 11); }
int main(int argc, char **argv) {
    if (argc == 2) return check(argv[1], 49);
    signal(SIGTRAP, trapped);
    signal(SIGILL, trapped);
    check(argv[1], -1);
    return 12;
}
EOF
xcrun clang -arch arm64 -c "$tmp/host.c" -o "$tmp/host.o"
xcrun clang++ -arch arm64 -std=c++17 -fno-exceptions -c src/os/macos/closed.cpp -o "$tmp/closed.o"

reject() {
    printf '%s\n' "$2" > "$tmp/bad.c"
    if "$cc" -j"${FTLC_JOBS:-4}" --emit-macho=arm64-macos --macho-closed --export=f "-O$level" "$tmp/bad.c" \
            -o "$tmp/bad.o" > "$tmp/log" 2>&1; then
        echo "accepted invalid module $2" >&2
        exit 1
    fi
    grep -Fq -- "$1" "$tmp/log" || { cat "$tmp/log"; exit 1; }
    test ! -e "$tmp/bad.o"
}
for level in 0 3; do
    for platform in arm64-ios-simulator arm64-macos; do
        "$cc" -j"${FTLC_JOBS:-4}" "--emit-macho=$platform" --macho-closed --export=check "-O$level" "$tmp/module.c" -o "$tmp/module.o"
        test "$(xcrun nm -gUj "$tmp/module.o")" = _check
        xcrun nm -gu "$tmp/module.o" > "$tmp/imports"
        for symbol in _close _fcntl _fstat _openat _hypercc_macho_errno _hypercc_macho_create; do
            grep -Fxq "$symbol" "$tmp/imports"
        done
    done
    xcrun clang++ -arch arm64 "$tmp/host.o" "$tmp/module.o" "$tmp/closed.o" -Wl,-dead_strip -o "$tmp/host"
    "$tmp/host" "$tmp/data"
    "$tmp/host" "$tmp/data" trap
    reject 'user imports' 'int g(void) __attribute__((import_name("g"))); int f(void) { return g(); }'
    reject 'pointer results' 'void *f(void) { return 0; }'
    reject 'flat C signature' 'int f(int (*p)(int)) { return p(1); }'
    reject 'flat C signature' 'struct S { int (*p)(int); }; int f(struct S *s) { return s->p(1); }'
    reject 'native function pointers' 'int f(long n) { return ((int (*)(int))n)(1); }'
    reject 'function IDs' $'#include <unistd.h>\nlong f(void) { return (long)close; }'
    reject 'native callbacks' 'int g(int x) { return x; } int f(void) { return !!__builtin_ftl_callback(g); }'
    reject TLS '_Thread_local volatile int x; int f(void) { return x; }'
done
echo 'Mach-O closed C module tests passed'
