#!/bin/bash
# macOS arm64 with the Xcode command line tools.
set -euo pipefail
cc=${1:?usage: bash tests/macho.sh /path/to/hypercc}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export FTLC_VERIFY_IR=1
# The wrapper must narrow the incoming register before its call consumes it.
cat > "$tmp/order.c" <<'EOF'
__attribute__((export_name("f"))) int f(int x) { return x + 1; }
int main(void) { return 0; }
EOF
"$cc" -O0 --emit-ir "$tmp/order.c" | awk '
    /^func __ftl_export\.f\(/ { wrapper = 1 }
    wrapper && / = Trunc / { truncation = NR }
    wrapper && / = Call @f / { call = NR }
    /^}/ { wrapper = 0 }
    END { exit !(truncation && truncation < call) }
'
cat > "$tmp/module.c" <<'EOF'
extern int adjust(int) __attribute__((import_name("host_adjust")));
__attribute__((export_name("native_callback"), noinline))
int callback(int x, int y, double z) { return adjust(x - y) + (int)z; }
EOF
cat > "$tmp/host.c" <<'EOF'
extern int native_callback(int, int, double);
int host_adjust(int n) { return n * 2; }
int main(void) {
    int (*volatile f)(int, int, double) = native_callback;
    return f(-2, 4, 9.0) != -3;
}
EOF

for level in 0 3; do
    for target in arm64-ios arm64-ios-simulator arm64-macos; do
        case "$target" in
            arm64-ios) platform=IOS ;;
            arm64-ios-simulator) platform=IOSSIMULATOR ;;
            arm64-macos) platform=MACOS ;;
        esac
        obj="$tmp/$target.o"
        "$cc" "--emit-macho=$target" "-O$level" "$tmp/module.c" -o "$obj"
        test ! -x "$obj"
        xcrun vtool -show-build "$obj" | grep -E "platform +$platform$"
        xcrun nm -g "$obj" | grep ' T _native_callback$'
        xcrun otool -rv "$obj" | grep 'BR26.*_host_adjust$'
    done
    xcrun libtool -static -o "$tmp/libtest.a" "$tmp/arm64-macos.o"
    xcrun clang -arch arm64 -Wl,-dead_strip "$tmp/host.c" "$tmp/libtest.a" -o "$tmp/test"
    "$tmp/test"
done

# Ordinary source units and executable output stay usable.
echo 'int main(void) { return 0; }' > "$tmp/main.c"
"$cc" -c "$tmp/main.c" -o "$tmp/main.o"
test "$(head -c 8 "$tmp/main.o")" = FTLCUNIT
"$cc" "$tmp/main.o" -o "$tmp/normal"
"$tmp/normal"

reject() {
    local reason=$1
    shift
    if "$cc" --emit-macho=arm64-ios "$@" -o "$tmp/bad.o" > "$tmp/log" 2>&1; then
        echo "accepted invalid input ($reason)" >&2
        exit 1
    fi
    grep -F -- "$reason" "$tmp/log" || { cat "$tmp/log"; exit 1; }
    test ! -e "$tmp/bad.o"
}
reject 'without -c' -c "$tmp/module.c"
reject 'without main' "$tmp/main.c"
reject 'duplicate --emit-macho' --emit-macho=arm64-macos "$tmp/module.c"
echo 'int f(void) { return 1; }' > "$tmp/bad.c"
reject 'requires a definition with export_name' "$tmp/bad.c"
echo '__attribute__((export_name("f"))) int f(void) { static volatile int v; return ++v; }' > "$tmp/bad.c"
reject 'supports text only' "$tmp/bad.c"
echo '__attribute__((export_name("f"))) int f(int a, ...) { return a; }' > "$tmp/bad.c"
reject 'numbers or pointers' "$tmp/bad.c"
echo '__attribute__((export_name("f"))) void f(void (*cb)(void)) { (void)cb; }' > "$tmp/bad.c"
reject 'function pointer' "$tmp/bad.c"
echo 'typedef int (*F)(int); __attribute__((export_name("f"))) F f(void) { return 0; }' > "$tmp/bad.c"
reject 'cannot return a function ID' "$tmp/bad.c"
echo 'int g(void) { return 7; } __attribute__((export_name("f"))) void *f(void) { return (void*)g; }' > "$tmp/bad.c"
reject 'cannot expose function IDs' "$tmp/bad.c"
cat > "$tmp/bad.c" <<'EOF'
__attribute__((export_name("f"))) int f(void) { return 1; }
__attribute__((export_name("f"))) int g(void) { return 2; }
EOF
reject 'conflicting symbol' "$tmp/bad.c"

# No indirect call from native objects can use an integer-ID dispatcher.
# Each case must be diagnosed before optimization can erase the evidence.
cat > "$tmp/field.c" <<'EOF'
struct ops { int (*cb)(int); };
__attribute__((export_name("f"))) int f(struct ops *o) { return o->cb(3); }
EOF
cat > "$tmp/indirect.c" <<'EOF'
typedef int (*Callback)(int);
__attribute__((export_name("f"))) int f(Callback *p) { return (*p)(3); }
EOF
cat > "$tmp/void.c" <<'EOF'
struct ops { void (*cb)(int); };
static void helper(struct ops *o) { o->cb(3); }
__attribute__((export_name("f"))) void f(struct ops *o) { helper(o); }
EOF
cat > "$tmp/errno.c" <<'EOF'
#include <errno.h>
extern void host_fail(void) __attribute__((import_name("host_fail")));
__attribute__((export_name("f"))) int f(void) { host_fail(); return errno; }
EOF
cat > "$tmp/runtime-result.c" <<'EOF'
#include <stdlib.h>
__attribute__((export_name("f"))) void *f(void) { return (void *)&free; }
EOF
cat > "$tmp/no-prototype.c" <<'EOF'
extern int hs() __attribute__((import_name("hs")));
__attribute__((export_name("f"))) int f(int x) { return hs(x,0,0,0,0,0,0,0,3,4); }
EOF
cat > "$tmp/unspecified-args.c" <<'EOF'
extern int hv() __attribute__((import_name("hv")));
__attribute__((export_name("f"))) int f(int x) { return hv(x, 2.0); }
EOF
cat > "$tmp/runtime-integer.c" <<'EOF'
#include <math.h>
__attribute__((export_name("f"))) unsigned long f(void) { return (unsigned long)&trunc; }
EOF
cat > "$tmp/runtime-argument.c" <<'EOF'
#include <stdlib.h>
extern void reg(void *) __attribute__((import_name("reg")));
__attribute__((export_name("f"))) void f(void) { reg((void *)&free); }
EOF
cat > "$tmp/add.c" <<'EOF'
__attribute__((export_name("f"))) int f(int *p) { return __atomic_fetch_add(p, 1, 5); }
EOF
cat > "$tmp/cas.c" <<'EOF'
__attribute__((export_name("f"))) int f(int *p) {
    int expected = 0;
    return __atomic_compare_exchange_n(p, &expected, 1, 0, 5, 5);
}
EOF
cat > "$tmp/load.c" <<'EOF'
struct ops { int (*cb)(int); };
static int unused(struct ops *o) { return o->cb(3); }
__attribute__((export_name("f"))) int f(int *p) {
    __atomic_store_n(p, 1, 3);
    return __atomic_load_n(p, 2);
}
EOF
for level in 0 3; do
    for kind in field indirect void; do
        reject 'indirect calls' "-O$level" "$tmp/$kind.c"
    done
    reject "global 'errno'" "-O$level" "$tmp/errno.c"
    for kind in result integer argument; do
        reject 'runtime function address' "-O$level" "$tmp/runtime-$kind.c"
    done
    for kind in no-prototype unspecified-args; do
        reject 'complete prototype' "-O$level" "$tmp/$kind.c"
    done
    for kind in add cas; do
        reject 'LSE' "-O$level" "$tmp/$kind.c"
    done
    "$cc" --emit-macho=arm64-ios "-O$level" "$tmp/load.c" -o "$tmp/load.o"
    "$cc" --emit-macho=arm64-macos "-O$level" "$tmp/add.c" -o "$tmp/add.o"
done
for mode in run --diff-opt; do
    if "$cc" "$mode" --emit-macho=arm64-macos "$tmp/module.c" > "$tmp/log" 2>&1; then
        echo "accepted --emit-macho in $mode" >&2
        exit 1
    fi
    grep -F "'--emit-macho=arm64-macos' cannot be used with" "$tmp/log"
done
echo '#if __FTLC__
const char *version = __VERSION__;
#endif' > "$tmp/version.c"
"$cc" -dM -E "$tmp/version.c" > "$tmp/macros"
grep -F '#define __FTLC__ 1' "$tmp/macros"
grep -F '#define __VERSION__ "hypercc ' "$tmp/macros"
"$cc" help all > "$tmp/help"
grep -F -- '--emit-macho=' "$tmp/help"
if grep -E '(^|[^/[:alnum:]_])(FTLC|ftlc)([^[:alnum:]_]|$)|rysana.com|upgrade' "$tmp/help"; then
    echo "stale compiler branding in help" >&2
    exit 1
fi
echo "Mach-O smoke tests passed"
