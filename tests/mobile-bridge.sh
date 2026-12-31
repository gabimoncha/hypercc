#!/usr/bin/env bash
# From the repository root with a plugin-enabled host driver.
set -euo pipefail
cc=${1:?pass the hypercc mobile plugin driver}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export FTLC_NOCACHE=1
example=plugins/mobile_bridge/example.cpp
gen="$tmp/gen"
generate() {
    { cat "$1"; echo; echo 'int main() { return 0; }'; } > "$tmp/main.cpp"
    "$cc" -std=c++23 --plugin-out="$2" "$tmp/main.cpp" -o "$tmp/discover"
}
generate "$example" "$gen"
generate "$example" "$tmp/repeat"
diff -r "$gen" "$tmp/repeat"
cat "$example" "$gen/MobileBridge.inc" > "$tmp/library.cpp"
cat > "$tmp/check.c" <<'EOF'
#include "MobileBridge.h"
int main(void) {
    return mobile_Layout(101, 9) != 83 || mobile_scale(-2.5, 0.5f) != -1.25 ||
           mobile_addRow(-7, 5) != -2;
}
EOF
cat > "$tmp/peer.c" <<'EOF'
struct table { int (*sum)(int, int); int (*layout)(int, int); double (*scale)(double, float); };
int visit(struct table *t) {
    if (t->layout(101, 9) != 83 || t->scale(-2.5, 0.5f) != -1.25) return -1;
    return t->sum(-11, 53);
}
EOF
cat "$tmp/library.cpp" "$gen/MobileCallbacks.inc" > "$tmp/callback.cpp"
cat >> "$tmp/callback.cpp" <<'EOF'
#include <dlfcn.h>
struct table { int (*sum)(int, int); int (*layout)(int, int); double (*scale)(double, float); };
int main(int argc, char **argv) {
    if (argc != 2) return 1;
    void *lib = dlopen(argv[1], RTLD_NOW);
    if (!lib) return 2;
    auto visit = (int (*)(table *))dlsym(lib, "visit");
    if (!visit) return 3;
    table t{callback_addRow(), callback_Layout(), callback_scale()};
    return visit(&t) != 42;
}
EOF
dynamic=(-std=c++23)
case $(uname -s) in
    Linux) dynamic+=(-fdlopen) ;;
    Darwin) ;;
    *) exit 2 ;;
esac
clang -shared -fPIC "$tmp/peer.c" -o "$tmp/peer.so"
if [[ -f ${JAVA_HOME:-}/include/jni.h ]]; then
    clang -Wall -Wextra -Werror -I"$JAVA_HOME/include" -I"$JAVA_HOME/include/$(uname -s | tr '[:upper:]' '[:lower:]')" \
        -c "$gen/MobileBridge.c" -o "$tmp/jni.o"
    nm -g "$tmp/jni.o" > "$tmp/jni.symbols"
    for symbol in callLayout callScale callAddRow; do
        grep -q "Java_org_hypercc_bridge_MobileBridge_$symbol$" "$tmp/jni.symbols"
    done
fi
for level in 0 3; do
    "$cc" -O"$level" "${dynamic[@]}" "$tmp/callback.cpp" -o "$tmp/callback"
    "$tmp/callback" "$tmp/peer.so"
    if [[ $(uname -s) == Darwin ]]; then
        "$cc" --emit-macho=arm64-macos --macho-cxx -DMOBILE_MACHO -O"$level" "$tmp/library.cpp" -o "$tmp/lib.o"
        clang -I"$gen" "$tmp/check.c" "$tmp/lib.o" -o "$tmp/check"
        "$tmp/check"
        cat > "$tmp/main.swift" <<'EOF'
precondition(MobileBridge.callLayout(101, 9) == 83)
precondition(MobileBridge.callScale(-2.5, 0.5) == -1.25)
precondition(MobileBridge.callAddRow(-7, 5) == -2)
EOF
        xcrun swiftc -module-cache-path "$tmp/modules" -import-objc-header "$gen/MobileBridge.h" \
            "$gen/MobileBridge.swift" "$tmp/main.swift" "$tmp/lib.o" -o "$tmp/swift"
        "$tmp/swift"
    fi
done
echo '[[mobile::export]] int p0(int x) noexcept {return x;}' > "$tmp/shadow.cpp"
generate "$tmp/shadow.cpp" "$tmp/shadow"
cat "$tmp/shadow/MobileBridge.inc" >> "$tmp/shadow.cpp"
echo 'int main() {return mobile_p0(17) != 17;}' >> "$tmp/shadow.cpp"
"$cc" "$tmp/shadow.cpp" -o "$tmp/shadow-test"
"$tmp/shadow-test"
reject() {
    echo "$1" > "$tmp/invalid.cpp"
    if generate "$tmp/invalid.cpp" "$tmp/bad" > "$tmp/log" 2>&1; then
        echo "accepted: $1" >&2
        exit 1
    fi
    grep -F "$2" "$tmp/log"
    test ! -e "$tmp/bad/MobileBridge.inc"
}
reject '[[mobile::export]] int f(int *p) noexcept {return *p;}' 'mobile values'
reject '[[mobile::export]] int f() {return 1;}' 'noexcept function'
reject 'struct [[mobile::export]] Empty { int x; };' 'invoke()'
reject '[[mobile::export]] int f() noexcept {return 1;} [[mobile::export]] int F() noexcept {return 2;}' 'duplicate mobile'
reject '[[mobile::export]] int f_g() noexcept {return 1;}' 'ASCII letters'
reject '[[mobile::export]] int f(int a, ...) noexcept {return a;}' 'variadic exports'
reject 'struct [[mobile::export]] S { private: int x; };' 'fields must be public'
reject 'struct [[mobile::export]] S { int x; private: int invoke() const noexcept {return x;} };' 'expected one invoke()'
reject 'struct [[mobile::export]] S { int x:2; };' 'bit-fields'
reject '[[mobile::export(7)]] int f() noexcept {return 1;}' 'takes no arguments'
reject '[[mobile::export]] int f(int,int,int,int,int,int,int) noexcept {return 1;}' 'six scalar'
echo 'mobile bridge passed'
