#!/bin/bash
# Apple silicon macOS. Exchange real SDK libc++ values with Clang under ARC.
set -euo pipefail
hc=$(cd "$(dirname "${1:?pass hypercc}")" && pwd)/$(basename "$1")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
export FTLC_VERIFY_IR=1
sdk=$(xcrun --sdk macosx --show-sdk-path)
cat > api.h <<'CPP'
#include <memory>
#include <functional>
#import <Foundation/Foundation.h>
#import <CoreGraphics/CGGeometry.h>
struct Item { id value; int number; };
Item *makeItems();
void dropItems(Item *);
@protocol Marker @end
int signature(id<Marker>, NSObject<Marker> *, NSArray<NSString *> *, NSString *const *, const id *);
int aggregate(NSString *);
@interface Owner : NSObject
- (instancetype)initWithPointer:(std::shared_ptr<void>)pointer;
- (void *)value;
@end
@interface Receiver : NSObject
+ (long)count:(std::shared_ptr<void>)pointer;
@end
long forwardCopy(const std::shared_ptr<void>&);
long forwardMove(std::shared_ptr<void>&);
struct Callback {
    void (^block)(NSError *);
    Callback(void (^)(NSError *));
    virtual ~Callback();
    virtual void run();
    inline int unused() const;
};
extern int calls;
bool borrowed(NSObject *__strong&& p, NSObject *expected);
void exerciseReferences(NSObject *__strong& p, NSObject *replacement);
int sdkChecks();
int optional(int) __attribute__((weak_import));
int probe();
using Action = void (^)(void);
Action keep(std::function<void()>);
CPP
cat > owner.mm <<'MM'
#include "api.h"
Item *makeItems() { return new Item[3]; }
void dropItems(Item *items) { delete[] items; }
int signature(id<Marker> a, NSObject<Marker> *b, NSArray<NSString *> *list, NSString *const *s, const id *p) {
    return !a && !b && list.count == 1 && !s && !p;
}
int aggregate(NSString *s) {
    NSRange hit = [s rangeOfString:@"bc"];
    CGRect rounded = CGRectIntegral(CGRectMake(0.5, 1.5, 2, 4));
    return hit.location == 1 && hit.length == 2 && rounded.size.width == 3 && rounded.size.height == 5;
}
@implementation Owner {
    std::shared_ptr<void> _pointer;
}
- (instancetype)initWithPointer:(std::shared_ptr<void>)pointer {
    if ((self = [super init])) _pointer = std::move(pointer);
    return self;
}
- (void *)value { return _pointer.get(); }
@end
long forwardCopy(const std::shared_ptr<void>& p) { return [Receiver count:p]; }
long forwardMove(std::shared_ptr<void>& p) { return [Receiver count:std::move(p)]; }
Callback::Callback(void (^b)(NSError *)) : block(b) {}
// The deleting destructor has its own locals. Its callee handles unwinding.
Callback::~Callback() { block(nil); }
void Callback::run() { ++calls; block(nil); }
int Callback::unused() const { return 7; }
static NSObject *__strong& slot(NSObject *__strong& p) { return p; }
bool borrowed(NSObject *__strong&& p, NSObject *expected) {
    NSObject *__strong& alias = slot(p);
    return alias == expected && &alias == &p;
}
struct Holder {
    NSObject *value;
    explicit Holder(NSObject *v) : value(v) {}
};
void exerciseReferences(NSObject *__strong& p, NSObject *replacement) {
    auto hold = std::make_shared<Holder>(std::forward<NSObject *>(p));
    slot(p) = replacement;
    std::function<void()> invoke = [hold] { [hold->value description]; };
    invoke();
}
int probe() { return optional ? optional(1) : 0; }
Action keep(std::function<void()> fn) { return ^{ fn(); }; }
MM
cat > peer.mm <<'MM'
#include "api.h"
#include <cassert>
#include <cstring>
#include <objc/runtime.h>
int calls;
static int deallocs;
@interface Counted : NSObject
@end
@implementation Counted
- (void)dealloc { ++deallocs; }
@end
int optional(int n) { return n + 4; }
struct Tracked {
    int *counter;
    explicit Tracked(int *p) : counter(p) {}
    ~Tracked() { ++*counter; }
};
@implementation Receiver
+ (long)count:(std::shared_ptr<void>)pointer { return pointer.use_count(); }
@end
int main() {
    int destroyed = 0;
    std::weak_ptr<int> captured;
    @autoreleasepool {
        Method m = class_getInstanceMethod([Owner class], @selector(initWithPointer:));
        assert(m && strstr(method_getTypeEncoding(m), @encode(std::shared_ptr<void>)));
        std::shared_ptr<void> p = std::make_shared<Tracked>(&destroyed);
        std::weak_ptr<void> weak = p;
        void *raw = p.get();
        Owner *a = [[Owner alloc] initWithPointer:p];
        assert([a value] == raw && p.use_count() == 2);
        assert(forwardCopy(p) == 3 && p.use_count() == 2);
        Owner *b = [[Owner alloc] initWithPointer:std::move(p)];
        assert(!p && weak.use_count() == 2 && [b value] == raw);
        a = nil;
        assert(weak.use_count() == 1 && destroyed == 0);
        p = weak.lock();
        assert(forwardMove(p) == 2 && !p && weak.use_count() == 1);
        b = nil;
        assert(weak.expired() && destroyed == 1);
        Owner *empty = [[Owner alloc] initWithPointer:p];
        assert(empty && ![empty value]);
        int delta = 3;
        Callback *cb = new Callback(^(NSError *e) { if (!e) calls += delta; });
        cb->run();
        delete cb;
        assert(calls == 7);
        NSObject *object = [NSObject new];
        assert(borrowed(std::move(object), object) && object);
        NSObject *first = [Counted new];
        NSObject *second = [Counted new];
        exerciseReferences(first, second);
        assert(first == second);
        first = second = nil;
        assert(probe() == 5);
        assert(sdkChecks() == 9);
        auto value = std::make_shared<int>(4);
        captured = value;
        Action action = keep([value] { ++*value; });
        action();
        assert(*value == 5);
    }
    assert(destroyed == 1 && captured.expired() && deallocs == 2);
    assert(aggregate(@"abcd") && signature(nil, nil, @[@"abc"], nullptr, nullptr));
    // The allocating side writes the cookie, the deleting side consumes it.
    for (int mode = 0; mode < 3; ++mode) {
        @autoreleasepool {
            Item *items = mode == 0 ? new Item[3] : makeItems();
            for (int i = 0; i < 3; ++i) {
                assert(items[i].value == nil);
                items[i].value = [Counted new];
                items[i].number = i;
            }
            if (mode == 1) delete[] items;
            else dropItems(items);
        }
        assert(deallocs == 2 + 3 * (mode + 1));
    }
}
MM
cat > sdk.mm <<'MM'
#include <atomic>
#include <cstring>
#include <tuple>
#if __has_feature(cxx_exceptions) || __has_extension(cxx_exceptions) || defined(__cpp_impl_coroutine) || __has_builtin(__builtin_coro_noop)
#error Unsupported SDK features advertised
#endif
#define QUERY(x) __has_builtin(x)
static_assert(QUERY(__builtin_operator_new) == 0 && QUERY(__builtin_operator_delete) == 0);
constinit std::atomic<signed char> initial{};
struct Value { int n; };
int sdkChecks() {
    Value v{2};
    std::get<0>(std::forward_as_tuple(v)).n = 9;
    return v.n + initial.load();
}
template<class T> struct State { static std::atomic<signed char> flag; };
template<class T> constinit std::atomic<signed char> State<T>::flag{};
inline int readFlag() { return State<int>::flag.load(); }
inline int indirect() { return readFlag(); }
#ifdef DIRECT
int use() { return indirect(); }
#elif defined(TABLE)
int (*table[])() = {indirect};
#endif
MM
exports() {
    xcrun nm -gm "$1" | awk '/ external / && !/\(undefined\)| weak / {print $NF}' | sort
}
for level in 0 3; do
    flags=(-isysroot "$sdk" -std=c++20 -fobjc-arc "-O$level")
    clang=(xcrun clang++ -arch arm64 "${flags[@]}")
    "$hc" --cache=off -j1 --emit-macho=arm64-macos --abi=itanium -c -stdlib=libc++ "${flags[@]}" owner.mm -o owner.o
    "${clang[@]}" -c owner.mm -o reference.o
    exports reference.o > want
    exports owner.o > have
    diff -u want have
    xcrun nm -m owner.o | grep 'weak external __Z8optionali' >/dev/null
    xcrun nm -uj owner.o | grep -E '^__ZdlPvm?$' >/dev/null
    xcrun nm -uj owner.o > imports
    grep -Fxq _objc_msgSend imports
    grep -Fxq _CGRectIntegral imports
    if grep -F __objc_import imports; then exit 1; fi
    native=("$hc" --cache=off -j1 --abi=itanium -c -stdlib=libc++ "${flags[@]}")
    "${native[@]}" sdk.mm -o sdk.o
    xcrun otool -l sdk.o > sections
    if grep -Eq 'sectname __(mod_init_func|init_offsets)' sections; then
        echo "constant initialization unexpectedly needs startup code" >&2
        exit 1
    fi
    for path in DIRECT TABLE; do
        if "${native[@]}" "-D$path" sdk.mm -o bad.o >log 2>&1; then
            echo "accepted shared static through $path" >&2
            exit 1
        fi
        grep -Fq "cannot share the variable 'State<int>::flag'" log
        test ! -f bad.o
    done
    "${clang[@]}" peer.mm owner.o sdk.o -framework Foundation -framework CoreGraphics -o run
    ./run
    if "$hc" --cache=off -j1 --abi=itanium -c "${flags[@]}" owner.mm -o bad.o >log 2>&1; then
        echo "accepted bundled C++ library in Objective-C++ Itanium mode" >&2
        exit 1
    fi
    grep -q 'requires -stdlib=libc++' log
    test ! -f bad.o
    echo 'int fail() { throw 1; }' > fail.mm
    if "$hc" --cache=off -j1 --abi=itanium -c -stdlib=libc++ "${flags[@]}" fail.mm -o bad.o >log 2>&1; then
        echo "accepted C++ exceptions in an Objective-C++ Itanium object" >&2
        exit 1
    fi
    grep -q 'does not support exceptions' log
    test ! -f bad.o
    cat > strong.mm <<'MM'
#import <Foundation/Foundation.h>
struct Item { NSObject *value; };
bool same(Item x, NSObject *p) { return x.value == p; }
MM
    if "$hc" --cache=off -j1 --abi=itanium -c -stdlib=libc++ "${flags[@]}" strong.mm -o bad.o >log 2>&1; then
        echo "accepted by-value ARC record with callee destruction" >&2
        exit 1
    fi
    grep -q 'strong ARC fields' log
    test ! -f bad.o
done
echo "Objective-C++ Itanium peer tests passed"
