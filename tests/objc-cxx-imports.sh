#!/bin/bash
# Apple silicon macOS. Link Objective-C++ calls against Clang C++ definitions.
set -euo pipefail
hc=$(cd "$(dirname "${1:?pass hypercc}")" && pwd)/$(basename "$1")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
export FTLC_VERIFY_IR=1
sdk=$(xcrun --sdk macosx --show-sdk-path)
cat > api.h <<'CPP'
namespace ui::display {
enum class Space { Standard, Wide };
struct Features { static bool wide(); };
int fromView(Space);
void select(Space);
int score(Space, double);
int score(int, double);
int optional(int) __attribute__((weak_import));
}
extern "C" int selected();
CPP
cat > view.mm <<'MM'
#import <Foundation/Foundation.h>
#include "api.h"
@interface DisplayProbe : NSObject
+ (int)check:(int)value;
@end
@implementation DisplayProbe
+ (int)check:(int)value {
    using namespace ui::display;
    Space s = value && Features::wide() ? Space::Wide : Space::Standard;
    select(s);
    return selected() + score(s, 2.5) + score(value, 3.5) + (optional ? optional(value) : 0);
}
@end
extern "C" int run(int value) { return [DisplayProbe check:value]; }
int ui::display::fromView(Space space) { return [DisplayProbe check:int(space)]; }
MM
cat > host.cpp <<'CPP'
#include "api.h"
namespace ui::display {
static Space current;
bool Features::wide() { return true; }
void select(Space s) { current = s; }
int score(Space s, double d) { return int(s) * 100 + int(2 * d); }
int score(int value, double d) { return value * 10 + int(2 * d); }
int optional(int) { return 1; }
}
int selected() { return int(ui::display::current); }
extern "C" int run(int);
int main() { return run(1) != 124 || run(0) != 13 || ui::display::fromView(ui::display::Space::Wide) != 124; }
CPP
reject() {
    printf '%s\n' "$1" > bad.mm
    if "$hc" --cache=off --emit-macho=arm64-macos -isysroot "$sdk" -O0 bad.mm -o bad.o > log 2>&1; then
        echo "accepted: $1" >&2
        exit 1
    fi
    grep -q 'declared but never defined' log || { cat log >&2; exit 1; }
    test ! -f bad.o
}
reject 'static int local(int); extern "C" int run() { return local(1); }'
reject 'namespace { int local(); } extern "C" int run() { return local(); }'
reject 'struct S { int get(); }; extern "C" int run(S *s) { return s->get(); }'
reject 'struct S { int value; }; int get(S); extern "C" int run() { return get(S{1}); }'
reject 'int get(const int&); extern "C" int run() { return get(1); }'
reject 'int get(int, ...); extern "C" int run() { return get(1, 2); }'
reject 'int get(int,int,int,int,int,int,int,int,int); extern "C" int run() { return get(1,2,3,4,5,6,7,8,9); }'
for level in 0 3; do
    "$hc" --cache=off --emit-macho=arm64-macos -isysroot "$sdk" -fobjc-arc "-O$level" view.mm -o view.o
    xcrun nm -m view.o > symbols
    grep -q 'weak external __ZN2ui7display8optionalEi' symbols
    xcrun clang++ -isysroot "$sdk" -arch arm64 -std=c++20 "-O$level" host.cpp view.o -framework Foundation -o run
    ./run
done
echo "Objective-C++ import tests passed"
