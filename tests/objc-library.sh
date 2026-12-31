#!/bin/bash
set -euo pipefail
hc=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
sdk=$(xcrun --sdk macosx --show-sdk-path)

cat > view.mm <<'EOF'
extern "C" void *memcpy(void *, const void *, unsigned long);
#include <string_view>
using namespace std::literals;
extern "C" int matches(const char *s) { return s == "0123456789abcd"sv; }
EOF
cat > pair.mm <<'EOF'
struct Pair { double x, y; };
extern "C" void scale(Pair p, long factor, Pair *out) {
    out->x = p.x * factor;
    out->y = p.y * factor;
}
EOF
cat > host.c <<'EOF'
typedef struct { double x, y; } Pair;
void scale(Pair, long, Pair *);
int matches(const char *);
int main(void) {
    if (!matches("0123456789abcd")) return 1;
    if (matches("0123456789abcD") || matches("0123456789abc")) return 2;
    Pair out = {0, 0};
    scale((Pair){2.75, -4.5}, 3, &out);
    return out.x != 8.25 || out.y != -13.5;
}
EOF
for opt in -O0 -O3; do
    for unit in view pair; do
        FTLC_VERIFY_IR=1 "$hc" --cache=off -j2 "$opt" --emit-macho=arm64-macos \
            -isysroot "$sdk" "$unit.mm" -o "$unit.o"
    done
    # Only a branch to _scale would recurse. The ABI wrapper must be
    # free to branch to its local l_scale implementation.
    xcrun otool -rv pair.o > relocs
    if grep -E 'BR26.*[[:space:]]_scale$' relocs; then exit 1; fi
    xcrun --sdk macosx clang "$opt" host.c view.o pair.o -o host
    ./host
done
echo "Objective-C++ library and aggregate entry tests passed"
