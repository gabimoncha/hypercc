#!/usr/bin/env bash
# From the repo root: bash tests/export-all-c.sh TARGET HYPERCC [path/to/sqlite3.c]
# TARGET is arm64-macos, arm64-ios-simulator, android-x64 or android-a64.
# The simulator pass verifies the link. Run arm64-macos for local execution.
# For SQLite, supply Expo SQLite 58.0.20's vendor/sqlite3/sqlite3.c with sqlite3.h beside it.
set -euo pipefail
target=${1:?missing target}
hc=${2:?missing compiler}
sqlite=${3:-}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export LC_ALL=C FTLC_NOCACHE=1 FTLC_VERIFY_IR=1
flags=(-std=gnu17 -fno-strict-aliasing)
sql=(-DSQLITE_ENABLE_BYTECODE_VTAB=1 -DSQLITE_TEMP_STORE=2 -DSQLITE_ENABLE_SESSION=1
     -DSQLITE_ENABLE_PREUPDATE_HOOK=1 -DSQLITE_ENABLE_MATH_FUNCTIONS=1 -DSQLITE_ENABLE_API_ARMOR=1
     -DSQLITE_ENABLE_FTS4=1 -DSQLITE_ENABLE_FTS3_PARENTHESIS=1 -DSQLITE_ENABLE_FTS5=1)
run=()
case "$target" in
    arm64-macos|arm64-ios-simulator)
        sdk=macosx
        triple=arm64-apple-macos11
        emit=("--emit-macho=$target")
        if [[ $target == arm64-ios-simulator ]]; then
            sdk=iphonesimulator
            triple=arm64-apple-ios16.4-simulator
            emit+=(-mios-simulator-version-min=16.4)
        fi
        common=(-target "$triple" -isysroot "$(xcrun --sdk "$sdk" --show-sdk-path)")
        cc=(xcrun clang "${common[@]}")
        ld=(xcrun clang++ "${common[@]}")
        nm=(xcrun nm -gU -P)
        cxx_emit=("${emit[@]}" --abi=itanium -c)
        sql+=(-DHAVE_USLEEP=1 -DSQLITE_ENABLE_LOCKING_STYLE=0)
        xcrun clang++ "${common[@]}" -std=c++17 -fno-exceptions -c src/os/macos/closed.cpp -o "$tmp/closed.o"
        libs=("$tmp/closed.o")
        ;;
    android-x64|android-a64)
        bin=$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin
        arch=x86_64
        emit=(--android-object --android-c-runtime)
        if [[ $target == android-a64 ]]; then
            arch=aarch64
            run=("${QEMU_AARCH64:?set QEMU_AARCH64 to run the arm64 test}")
        else
            emit+=(-funwind-tables -fstack-protector-strong)
        fi
        cc=("$bin/$arch-linux-android24-clang")
        ld=("$bin/$arch-linux-android29-clang" -static)
        nm=("$bin/llvm-nm" -g --defined-only -P)
        cxx_emit=(--abi=itanium -c)
        sql+=(-D_BSD_SOURCE=1)
        libs=(-lm -ldl)
        ;;
    *) echo "Unknown target $target" >&2; exit 1;;
esac
symbols() {
    "${nm[@]}" "$1" | awk 'NF >= 2 { print $1, ($2 ~ /^[TtWw]$/ ? "function" : "data") }' | sort
}
visibility() {
    case "$target" in
        arm64-*)
            xcrun nm -gmU "$1" | awk '{print $NF, /private external/ ? "HIDDEN" : "DEFAULT"}' | sort ;;
        android-*)
            "$bin/llvm-readelf" --symbols --wide "$1" |
                awk '$5 ~ /^(GLOBAL|WEAK)$/ && $7 != "UND" {print $8, $6}' | sort ;;
    esac
}
execute() {
    case "$target" in
        arm64-ios-simulator) ;;
        android-a64) "${run[@]}" "$1" ;;
        *) "$1" ;;
    esac
}
reject() {
    local reason=$1
    shift
    rm -f "$tmp/rejected.o"
    if "$hc" -j1 --cache=off "$@" -o "$tmp/rejected.o" > "$tmp/log" 2>&1; then
        echo "accepted unsupported input $*" >&2
        exit 1
    fi
    grep -Fq -- "$reason" "$tmp/log" || { cat "$tmp/log"; exit 1; }
    test ! -e "$tmp/rejected.o"
}
check() {
    local src=$1 peer=$2
    shift 2
    "${cc[@]}" "${flags[@]}" "$opt" "$@" -c "$src" -o "$tmp/clang.o"
    "$hc" -j1 --cache=off "${emit[@]}" --export-all-c "${flags[@]}" "$opt" "$@" "$src" -o "$tmp/hyper.o"
    symbols "$tmp/clang.o" > "$tmp/reference"
    symbols "$tmp/hyper.o" > "$tmp/actual"
    diff -u "$tmp/reference" "$tmp/actual"
    visibility "$tmp/clang.o" > "$tmp/clang.visibility"
    visibility "$tmp/hyper.o" > "$tmp/hyper.visibility"
    diff -u "$tmp/clang.visibility" "$tmp/hyper.visibility"
    if [[ $target == arm64-ios-simulator ]]; then
        xcrun vtool -show-build "$tmp/hyper.o" > "$tmp/build"
        grep -Eq 'platform +IOSSIMULATOR$' "$tmp/build"
        grep -Eq 'minos +16\.4$' "$tmp/build"
    fi
    "${cc[@]}" "$opt" -fPIC -Wall -Wextra -Werror -I"$(dirname "$src")" -c "$peer" -o "$tmp/peer.o"
    if [[ $target == android-* ]]; then
        "${cc[@]}" -shared -Wl,-z,text,--no-undefined "$tmp/peer.o" "$tmp/hyper.o" "${libs[@]}" -o "$tmp/libpeer.so"
    fi
    "${ld[@]}" "$tmp/peer.o" "$tmp/hyper.o" "${libs[@]}" -o "$tmp/test"
    execute "$tmp/test"
    echo "PASS $target $opt $(basename "$src") $(wc -l < "$tmp/actual") external definitions"
}
if [[ -n $sqlite ]]; then
    hash=(shasum -a 256)
    if command -v sha256sum >/dev/null; then hash=(sha256sum); fi
    test "$("${hash[@]}" "$sqlite" | awk '{ print $1 }')" = fe290b96a95e0f5f40230251f532400d2c54766c99922b70f49b26c96bb9f4b1
    test "$("${hash[@]}" "$(dirname "$sqlite")/sqlite3.h" | awk '{ print $1 }')" = fe0c05f0785bea26bbd193fa637828247eee5a99fba3ce40f9e3e361a10ae2ab
fi
echo 'int lone; const int read_only = 73; static int hidden;' > "$tmp/data.c"
"$hc" -j1 --cache=off "${emit[@]}" --export-all-c "$tmp/data.c" -o "$tmp/data.o"
symbols "$tmp/data.o" | sed 's/^_//' > "$tmp/data"
diff -u <(printf 'lone data\nread_only data\n') "$tmp/data"
cat > "$tmp/weak.c" <<'EOF'
__attribute__((weak)) int w(int x) { return x; }
int callw(int x) { return w(x); }
int (*address(void))(int) { return w; }
EOF
cat > "$tmp/override.c" <<'EOF'
int callw(int);
int (*address(void))(int);
int w(int x) { return x + 100; }
int main(void) { return callw(1) != 101 || address() != w; }
EOF
cat > "$tmp/visibility.c" <<'EOF'
__attribute__((visibility("hidden"))) int private_value = 19;
__attribute__((visibility("default"))) int public_value = 23;
__attribute__((visibility("hidden"))) int private_fn(void);
int private_fn(void) { return private_value; }
int public_fn(void) __attribute__((__visibility__("default")));
int public_fn(void) { return public_value; }
int ordinary(void) { return private_fn() + public_fn(); }
EOF
cp "$tmp/visibility.c" "$tmp/visibility.cpp"
cat >> "$tmp/visibility.cpp" <<'EOF'
namespace __attribute__((visibility("hidden"))) Hidden {
int member() { return 7; }
int value = 5;
namespace Nested { int nested() { return 4; } }
__attribute__((visibility("default"))) int visible() { return 1; }
}
namespace Hidden { int reopened() { return 2; } }
namespace Public __attribute__((visibility("default"))) {
struct Base { virtual int method(); };
int Base::method() { return 9; }
int value = 8;
int member() { return 6; }
}
EOF
for ext in c cpp; do
    if [[ $ext == c ]]; then mode=("${emit[@]}" --export-all-c); else mode=("${cxx_emit[@]}"); fi
    for vis in default hidden; do
        "${cc[@]}" -fvisibility="$vis" -c "$tmp/visibility.$ext" -o "$tmp/clang.o"
        "$hc" -j1 --cache=off "${mode[@]}" -fvisibility="$vis" "$tmp/visibility.$ext" -o "$tmp/hyper.o"
        visibility "$tmp/clang.o" > "$tmp/clang.visibility"
        visibility "$tmp/hyper.o" > "$tmp/hyper.visibility"
        grep -q ' HIDDEN$' "$tmp/clang.visibility"
        grep -q ' DEFAULT$' "$tmp/clang.visibility"
        diff -u "$tmp/clang.visibility" "$tmp/hyper.visibility"
    done
    echo 'int value __attribute__((section("__DATA,__mine"))) = 7;' > "$tmp/bad.$ext"
    reject 'explicit data sections' "${mode[@]}" "$tmp/bad.$ext"
    echo '__attribute__((section("__TEXT,__mine"))) int f(void) { return 7; }' > "$tmp/bad.$ext"
    reject 'explicit function sections' "${mode[@]}" "$tmp/bad.$ext"
    reject 'only -fvisibility' "${mode[@]}" -fvisibility=protected "$tmp/visibility.$ext"
    reject 'do not support -ffunction-sections' "${mode[@]}" -fdata-sections "$tmp/visibility.$ext"
    printf '%s\n' '#pragma GCC visibility push(hidden)' 'int f(void) { return 0; }' \
        '#pragma GCC visibility pop' > "$tmp/bad.$ext"
    reject '#pragma GCC visibility' "${mode[@]}" "$tmp/bad.$ext"
    echo '_Pragma("GCC visibility push(hidden)") int x = 1;' > "$tmp/bad.$ext"
    reject '#pragma GCC visibility' "${mode[@]}" "$tmp/bad.$ext"
done

cat > "$tmp/box.cpp" <<'EOF'
template<class T> struct Box { int get(); };
template<class T> int Box<T>::get() { return 3; }
template struct Box<int>;
int keep() { return 1; }
EOF
reject 'explicit instantiation definitions' "${cxx_emit[@]}" "$tmp/box.cpp"
echo 'template<class T> T id(T t) { return t; } template int id<int>(int);' > "$tmp/bad.cpp"
reject 'explicit instantiation definitions' "${cxx_emit[@]}" "$tmp/bad.cpp"
for escape in 'Fn fetch() { return &shared; }' 'Fn selectFn(bool b) { return b ? shared : local; }' \
              'Fn published = &shared;'; do
    printf '%s\n' 'using Fn = int(*)(); inline int shared() { return 3; }' \
        'static inline int local() { return 4; }' "$escape" > "$tmp/bad.cpp"
    reject 'cannot export the address of inline function' "${cxx_emit[@]}" "$tmp/bad.cpp"
done
cat > "$tmp/local.cpp" <<'EOF'
template<class T> struct Box { int get(); };
extern template struct Box<int>;
inline int shared() { return 3; }
static inline int local() { return 4; }
using Fn = int(*)();
Fn fetch() { return &local; }
int keep() { Fn p = &shared; return p() + shared(); }
EOF
"$hc" -j1 --cache=off "${cxx_emit[@]}" "$tmp/local.cpp" -o "$tmp/local.o"

if [[ $target == arm64-* ]]; then
    cat > "$tmp/optional.c" <<'EOF'
#if !__has_attribute(weak_import) || !__has_attribute(availability)
#error missing Apple import attributes
#endif
extern int maybe(int) __attribute__((weak_import));
extern int optionalData __attribute__((weak_import));
extern int future(void) __attribute__((availability(macos,introduced=99.0.1),availability(ios,introduced=99.0.1)));
extern int anchor(void);
int query(void) { return (maybe ? maybe(4) : 0) + (future ? future() : 0) + anchor(); }
int *optionalAddress(void) { return &optionalData; }
EOF
    cp "$tmp/optional.c" "$tmp/optional.cpp"
    imports() {
        xcrun nm -um "$1" | awk '/maybe|optionalData|future|anchor/ {print $NF, /weak external/ ? "weak" : "strong"}' | sort
    }
    for ext in c cpp; do
        if [[ $ext == c ]]; then mode=("${emit[@]}" --export-all-c); else mode=("${cxx_emit[@]}"); fi
        "${cc[@]}" -Wno-unguarded-availability-new -c "$tmp/optional.$ext" -o "$tmp/clang.o"
        imports "$tmp/clang.o" > "$tmp/clang.imports"
        test "$(grep -c ' weak$' "$tmp/clang.imports")" -eq 3
        test "$(grep -c ' strong$' "$tmp/clang.imports")" -eq 1
        exceptions_modes=(-fno-exceptions)
        if [[ $ext == cpp ]]; then exceptions_modes+=(-fexceptions); fi
        for exceptions in "${exceptions_modes[@]}"; do
            "$hc" -j1 --cache=off "${mode[@]}" "$exceptions" "$tmp/optional.$ext" -o "$tmp/hyper.o"
            imports "$tmp/hyper.o" > "$tmp/hyper.imports"
            diff -u "$tmp/clang.imports" "$tmp/hyper.imports"
        done
    done
fi
for opt in -O0 -O3; do
    # Clang demonstrates the required strong override. Hypercc must decline
    # the weak definition until it can preserve both call and address binding.
    "${cc[@]}" "$opt" -c "$tmp/weak.c" -o "$tmp/weak.o"
    "${cc[@]}" "$opt" -c "$tmp/override.c" -o "$tmp/override.o"
    "${ld[@]}" "$tmp/weak.o" "$tmp/override.o" -o "$tmp/override"
    execute "$tmp/override"
    reject 'weak function overrides' "${emit[@]}" --export-all-c "$opt" "$tmp/weak.c"
    check tests/export-all-c.c tests/export-all-c-peer.c
    if [[ -n $sqlite ]]; then check "$sqlite" tests/export-all-c-sqlite.c "${sql[@]}"; fi
done
