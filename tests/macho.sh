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
# The serialized unit now occupies a Mach-O LC_NOTE payload.
xcrun otool -l "$tmp/main.o" > "$tmp/commands"
grep -q 'LC_NOTE' "$tmp/commands"
test "$(dd if="$tmp/main.o" bs=1 skip=72 count=8 2>/dev/null)" = FTLCUNIT
"$cc" "$tmp/main.o" -o "$tmp/normal"
"$tmp/normal"

# Executables retain the upstream callback adapter. A loaded library must
# receive a callable address even when it is hidden inside a struct.
cat > "$tmp/library.c" <<'EOF'
struct API { int (*adjust)(int); };
int invoke(struct API *api) { return api->adjust(39); }
EOF
cat > "$tmp/client.c" <<'EOF'
#include <dlfcn.h>
struct API { int (*adjust)(int); };
static int adjust(int x) { return x + 3; }
int main(int argc, char **argv) {
    void *lib = dlopen(argv[1], RTLD_NOW);
    if (!lib) return 1;
    int (*invoke)(struct API *) = (int (*)(struct API *))dlsym(lib, "invoke");
    struct API api = {__builtin_ftl_callback(adjust)};
    return !invoke || invoke(&api) != 42 || dlclose(lib);
}
EOF
xcrun clang -arch arm64 -dynamiclib "$tmp/library.c" -o "$tmp/library.dylib"
for level in 0 3; do
    "$cc" "-O$level" "$tmp/client.c" -o "$tmp/client"
    "$tmp/client" "$tmp/library.dylib"
done

# Cache replays must preserve object bytes and permissions. Full verification
# must rebuild the object even after an ordinary hit.
(
    unset FTLC_NOCACHE FTLC_VERIFY_IR
    export FTLC_CACHE_DIR="$tmp/cache"
    build=("$cc" --cache --emit-macho=arm64-macos "$tmp/module.c" -o "$tmp/cached.o")
    "${build[@]}"
    mv "$tmp/cached.o" "$tmp/original.o"
    "${build[@]}"
    cmp "$tmp/original.o" "$tmp/cached.o"
    test ! -x "$tmp/cached.o"
    FTLC_CACHE_VERIFY=full "${build[@]}" 2>"$tmp/verify"
    grep -q 'build cache: complete result verified' "$tmp/verify"
    cmp "$tmp/original.o" "$tmp/cached.o"
)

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
cat > "$tmp/plain.c" <<'EOF'
static int local(int n) { return n + 4; }
int first(int n) { return local(n); }
unsigned second(unsigned short n) { return n * 2; }
long stack(int a, int b, int c, int d, int e, int f, int g, int h, long i) { return i - a; }
int unused(void) { return 0; }
EOF
cat > "$tmp/caller.c" <<'EOF'
int first(int);
unsigned second(unsigned short);
long stack(int, int, int, int, int, int, int, int, long);
int main(void) { return first(-5) != -1 || second(13) != 26 || stack(3,2,3,4,5,6,7,8,11) != 8; }
EOF
for level in 0 3; do
    for target in arm64-ios arm64-ios-simulator arm64-macos; do
        "$cc" "-O$level" --export=first "--emit-macho=$target" --export=second --export=stack \
            "$tmp/plain.c" -o "$tmp/plain.o"
        test "$(xcrun nm -gUj "$tmp/plain.o" | LC_ALL=C sort)" = "$(printf '_first\n_second\n_stack')"
    done
    xcrun clang -arch arm64 "$tmp/caller.c" "$tmp/plain.o" -o "$tmp/caller"
    "$tmp/caller"
done
echo 'inline int f(int n) { return n; }' > "$tmp/inl.c"
reject 'inline-only' --export=f "$tmp/inl.c"
echo 'extern int f(int); int g(int n) { return f(n); }' > "$tmp/decl.c"
reject 'inline-only' --export=f "$tmp/inl.c" "$tmp/decl.c"
reject 'inline-only' --export=f "$tmp/decl.c" "$tmp/inl.c"
"$cc" --emit-macho=arm64-macos -fgnu89-inline --export=f "$tmp/inl.c" -o "$tmp/gnu.o"
echo 'extern int f(int);' >> "$tmp/inl.c"
"$cc" --emit-macho=arm64-macos --export=f "$tmp/inl.c" -o "$tmp/ext.o"
echo 'extern inline int f(int n) { return n; }' > "$tmp/inl.c"
reject 'inline-only' -fgnu89-inline --export=f "$tmp/inl.c"
echo 'extern inline __attribute__((gnu_inline)) int f(int n) { return n; }' > "$tmp/inl.c"
reject 'inline-only' --export=f "$tmp/inl.c"
echo 'int f(int); int f(c) char c; {return c;}' > "$tmp/old.c"
echo 'int (f)(c) char c; {return c;}' > "$tmp/paren.c"
"$cc" -std=gnu17 -c "$tmp/paren.c" -o "$tmp/paren.o"
for level in 0 3; do
    reject 'fixed C prototype' -std=gnu17 "-O$level" --export=f "$tmp/old.c"
    reject 'fixed C prototype' -std=gnu17 "-O$level" --export=f "$tmp/paren.c"
    reject 'fixed C prototype' -std=gnu17 "-O$level" --export=f "$tmp/paren.o"
done
echo '__attribute__((weak)) int f(void) { return 1; }' > "$tmp/weak.c"
reject 'weak linkage' --export=f "$tmp/weak.c"
echo 'int f(void) __asm__("_g"); int f(void) { return 1; }' > "$tmp/label.c"
reject 'asm labels' --export=f "$tmp/label.c"
echo 'unsigned long strlen(const char *s) { return 1; }' > "$tmp/runtime.c"
reject 'bundled runtime' --export=strlen "$tmp/runtime.c"
reject 'no external C definition' --export=local "$tmp/plain.c"
reject 'no external C definition' --export=missing "$tmp/plain.c"
reject 'conflicting export_name' --export=callback "$tmp/module.c"
echo 'int var(int n, ...) { return n; }' > "$tmp/var.c"
reject 'fixed C prototype' --export=var "$tmp/var.c"
echo 'int f(int x) { return x; }' > "$tmp/plain.cpp"
reject 'C sources only' --macho-cxx --export=f "$tmp/plain.cpp"
if "$cc" --export=main "$tmp/main.c" -o "$tmp/bad" > "$tmp/log" 2>&1; then exit 1; fi
grep -q -- '--export requires --emit-macho' "$tmp/log"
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
