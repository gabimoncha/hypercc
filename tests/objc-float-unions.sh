#!/bin/bash
set -euo pipefail
cc=${1:?pass the Apple arm64 compiler}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
sdk=$(xcrun --sdk macosx --show-sdk-path)
cat > "$work/shared.h" <<'EOF'
typedef union { float v[3]; struct { float x, y, z; }; } Triple;
typedef struct { union { double x, y; }; double tail; } Pair;
typedef union { float a; int b; } Mixed;
Triple host(Triple);
Pair pair(Pair);
Mixed mixed(Mixed);
Triple roundtrip(Triple);
Pair twice(Pair);
Mixed integers(Mixed);
EOF
cat > "$work/impl.m" <<'EOF'
#include "shared.h"
Triple roundtrip(Triple t) { t.v[1] += 5; return host(t); }
Pair twice(Pair p) { p.tail *= 2; return pair(p); }
Mixed integers(Mixed m) { m.b += 4; return mixed(m); }
EOF
cat > "$work/host.c" <<'EOF'
#include "shared.h"
Triple host(Triple t) { t.x += 3; t.z += 4; return t; }
Pair pair(Pair p) { p.x *= 5; return p; }
Mixed mixed(Mixed m) { m.b += 9; return m; }
int main(void) {
    Triple t = roundtrip((Triple){{1, 2, 3}});
    Pair p = twice((Pair){{4}, 6});
    Mixed m = integers((Mixed){.b = 13});
    return t.x != 4 || t.y != 7 || t.z != 7 || p.y != 20 || p.tail != 12 || m.b != 26;
}
EOF
for level in -O0 -O3; do
    "$cc" --cache=off --emit-macho=arm64-macos -isysroot "$sdk" "$level" "$work/impl.m" -o "$work/impl.o"
    xcrun --sdk macosx clang "$level" "$work/host.c" "$work/impl.o" -lobjc -o "$work/test"
    "$work/test"
    echo "Apple float unions passed $level"
done
