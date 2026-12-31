#!/bin/bash
# Apple silicon macOS. Link Objective-C++ calls against Clang C++ definitions.
set -euo pipefail
hc=$(cd "$(dirname "${1:?pass hypercc}")" && pwd)/$(basename "$1")
adapter=$(cd "$(dirname "$0")/../src/os/macos" && pwd)/objc_function.cpp
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
export FTLC_VERIFY_IR=1
sdk=$(xcrun --sdk macosx --show-sdk-path)
cat > api.h <<'CPP'
#include <mutex>
#include <functional>
namespace ui::display {
enum class Space { Standard, Wide };
struct Features { static bool wide(); };
class Settings {
    std::mutex lock;
    int scale = 17;
    Settings() = default;
    ~Settings() = default;
public:
    Settings(const Settings&) = delete;
    Settings& operator=(const Settings&) = delete;
    static Settings& current();
    int adjust(Space, int) const;
};
struct __attribute__((packed)) Header {
    union { unsigned long magic; unsigned words[2]; };
    unsigned version;
};
Space parse(const Header&);
void submit(std::function<void()>);
NSString *label(NSURL *);
int length(NSString *);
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
extern "C" int inspect(unsigned version) {
    using namespace ui::display;
    Header header;
    header.magic = 0x1122334455667788UL;
    header.version = version;
    auto& settings = Settings::current();
    return settings.adjust(parse(header), 5);
}
NSString *ui::display::label(NSURL *url) { return [url lastPathComponent]; }
extern "C" void schedule(int *out, NSString *text) {
    dispatch_block_t block = ^{ *out += ui::display::length(text); };
    ui::display::submit(block);
}
extern "C" void scheduleLiteral(int *out, int add) {
    ui::display::submit(^{ *out += add; });
}
MM
# No tuple, ranges or mutex header to supply tuple_cat's primary template.
cat > algorithms.mm <<'MM'
#import <Foundation/Foundation.h>
#import <algorithm>
#import <numeric>
extern "C" int total(int value) {
    int values[] = {value, 3, 5};
    return std::accumulate(values, values + 3, 0) + std::count(values, values + 3, 3);
}
MM
cat > host.mm <<'CPP'
#import <Foundation/Foundation.h>
#include "api.h"
namespace ui::display {
static Space current;
bool Features::wide() { return true; }
Settings& Settings::current() { static Settings s; return s; }
int Settings::adjust(Space s, int value) const {
    return this == &current() ? scale * int(s) + value : -1;
}
Space parse(const Header& h) {
    return h.magic == 0x1122334455667788UL && h.version == 3 ? Space::Wide : Space::Standard;
}
static std::function<void()> pending;
void submit(std::function<void()> job) { pending = std::move(job); }
int length(NSString *text) { return (int)text.length; }
void select(Space s) { current = s; }
int score(Space s, double d) { return int(s) * 100 + int(2 * d); }
int score(int value, double d) { return value * 10 + int(2 * d); }
int optional(int) { return 1; }
}
int selected() { return int(ui::display::current); }
extern "C" int run(int);
extern "C" int inspect(unsigned);
extern "C" int total(int);
extern "C" void schedule(int *, NSString *);
extern "C" void scheduleLiteral(int *, int);
int main() {
    using namespace ui::display;
    int totalled = 0;
    __weak NSString *observed;
    @autoreleasepool {
        if (![label([NSURL URLWithString:@"https://example.com/view"]) isEqual:@"view"]) return 2;
        NSMutableString *text = [NSMutableString stringWithString:@"view"];
        observed = text;
        schedule(&totalled, text);
    }
    @autoreleasepool {
        if (!observed || !pending) return 3;
        auto copy = pending;
        scheduleLiteral(&totalled, 7);
        copy();
        pending();
        pending = {};
    }
    if (observed || totalled != 11) return 4;
    return run(1) != 124 || run(0) != 13 || ui::display::fromView(ui::display::Space::Wide) != 124
        || inspect(3) != 22 || inspect(4) != 5 || total(3) != 13 || total(7) != 16;
}
CPP
reject() {
    printf '%s\n' "$1" > bad.mm
    for level in 0 3; do
        if "$hc" --cache=off --emit-macho=arm64-macos -isysroot "$sdk" "-O$level" bad.mm -o bad.o > log 2>&1; then
            echo "accepted at -O$level: $1" >&2
            exit 1
        fi
        grep -q "${2:-declared but never defined}" log || { cat log >&2; exit 1; }
        test ! -f bad.o
    done
}
reject 'static int local(int); extern "C" int run() { return local(1); }'
reject 'namespace { int local(); } extern "C" int run() { return local(); }'
reject 'struct S { int get(); }; extern "C" int run(S *s) { return s->get(); }'
reject 'struct S { int value; }; int get(S); extern "C" int run() { return get(S{1}); }'
reject 'int get(const int&); extern "C" int run() { return get(1); }'
reject 'struct S { int value; }; int get(S&); extern "C" int run() { S s{}; return get(s); }'
reject 'struct S { int value; }; int get(S&&); extern "C" int run() { return get(S{}); }'
reject 'struct S { virtual int get() const; }; extern "C" int run(S *s) { return s->S::get(); }'
reject 'struct S { int get(int,int,int,int,int,int,int,int) const; };
extern "C" int run(S *s) { return s->get(1,2,3,4,5,6,7,8); }'
reject 'struct S { int n; }; int get(const S&) __attribute__((import_name("read_s")));
extern "C" int run(S *s) { return get(*s); }' 'must be numbers or pointers'
for access in 'sizeof(s)' 'alignof(S)' '(&s + 1)->get()' 's.n'; do
    reject "#include <mutex>
class S {
    std::mutex lock;
    int n;
    S() = default;
    ~S() = default;
    friend int inspect(S&);
public:
    S(const S&) = delete;
    S& operator=(const S&) = delete;
    static S& current();
    int get() const;
};
inline int inspect(S& s) { return $access; }
extern \"C\" int run() { return inspect(S::current()); }"
done
reject '#include <functional>
int get(const std::function<void()>&); extern "C" int run() { return get([] {}); }'
reject '#include <string>
struct S { std::string text; }; int get(const S&); extern "C" int run(S *s) { return get(*s); }'
reject '#include <memory>
extern "C" void take(std::shared_ptr<void> p) {}' 'cannot cross a native call'
reject '#include <string>
extern "C" void take(std::string text) {}' 'cannot cross a native call'
reject '#include <functional>
void use(std::function<void()>); extern "C" void run() { use(^(int) {}); }' 'a block can only initialize'
reject '#include <functional>
void use(std::function<void(int)>); extern "C" void run() { use(^{}); }' 'a block can only initialize'
reject '#include <functional>
void use(std::function<void()>) {} extern "C" void run() { use(^{}); }' 'a block can only initialize'
reject '#include <functional>
void use(std::function<void()>) __attribute__((weak_import)); extern "C" void run() { use(^{}); }' 'ordinary external C++ function'
reject '#include <functional>
namespace jobs { void use(std::function<void()>) asm("renamed_call"); }
extern "C" void run() { jobs::use(^{}); }' 'ordinary external C++ function'
reject 'int get(int, ...); extern "C" int run() { return get(1, 2); }'
reject 'int get(int,int,int,int,int,int,int,int,int); extern "C" int run() { return get(1,2,3,4,5,6,7,8,9); }'
for level in 0 3; do
    "$hc" --cache=off --emit-macho=arm64-macos -isysroot "$sdk" -fobjc-arc "-O$level" view.mm -o view.o
    "$hc" --cache=off --emit-macho=arm64-macos -isysroot "$sdk" -fobjc-arc "-O$level" algorithms.mm -o algorithms.o
    xcrun nm -m view.o > symbols
    grep -q 'weak external __ZN2ui7display8optionalEi' symbols
    clang=(xcrun clang++ -isysroot "$sdk" -arch arm64 -std=c++20 "-O$level")
    "${clang[@]}" -fno-exceptions -c "$adapter" -o adapter.o
    "${clang[@]}" -fobjc-arc -c host.mm -o host.o
    if "${clang[@]}" host.o view.o algorithms.o -framework Foundation -o missing > log 2>&1; then
        echo "linked a callback without its host adapter" >&2
        exit 1
    fi
    grep -q '_hypercc_macho_call_block' log || { cat log >&2; exit 1; }
    "${clang[@]}" host.o view.o algorithms.o adapter.o -framework Foundation -o run
    ./run
done
echo "Objective-C++ import tests passed"
