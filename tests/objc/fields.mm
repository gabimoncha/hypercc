#import <Foundation/Foundation.h>
#include <optional>
#include <utility>
#include <functional>
#include <type_traits>

static int live, failures;
#define CHECK(...) do { if (!(__VA_ARGS__)) { ++failures; printf("line %d: %s\n", __LINE__, #__VA_ARGS__); } } while (0)
@interface Token : NSObject
@end
@implementation Token
- (instancetype)init { self = [super init]; if (self) ++live; return self; }
- (void)dealloc { --live; }
@end

struct Edit { int n; __strong Token *first; Token *second; };
static_assert(!std::is_trivially_default_constructible_v<Edit>);
static_assert(!std::is_trivially_copyable_v<Edit>);
static_assert(!std::is_trivially_destructible_v<Edit>);
struct Owner {
    Token *value;
    Owner(Token *x) : value(x) {}
    ~Owner() { CHECK(value != nil); }
};
static auto capture(Token *t) {
    return [t] { return t != nil; };
}

extern "C" int run(void) {
    int (*twice)(int) = [](int x) { return x * 2; };
    CHECK(twice(3) == 6);
    @autoreleasepool {
        Owner owner([Token new]);
        Token *next = [Token new];
        @autoreleasepool {
            Token *old = std::exchange(owner.value, next);
            CHECK(live == 2 && old != next && owner.value == next);
            old = nil;
        }
        CHECK(live == 1);
        next = nil;
        CHECK(live == 1);
        Token *moved = [Token new];
        @autoreleasepool { std::exchange(owner.value, std::move(moved)); }
        CHECK(!moved && live == 1 && owner.value);
        Edit edit{0, [Token new], nil};
        Token *taken = std::exchange(edit.first, edit.first);
        CHECK(!edit.first && taken);
    }
    CHECK(live == 0);
    @autoreleasepool {
        Edit empty;
        CHECK(!empty.first && !empty.second);
        Edit a{1, [Token new], [Token new]};
        CHECK(live == 2);
        Edit b = a;
        a.first = a.second = nil;
        CHECK(live == 2);
        empty = b;
        b = b;
        Edit c = std::move(b);
        CHECK(!b.first && !b.second && c.first == empty.first);
        c = std::move(c);
        CHECK(c.first == empty.first);
        empty = std::move(c);
        CHECK(!c.first && !c.second && live == 2);
        empty.first = [Token new];
        CHECK(live == 2);
    }
    CHECK(live == 0);
    @autoreleasepool {
        std::optional<Edit> pending;
        pending = Edit{.n = 2, .first = [Token new], .second = [Token new]};
        CHECK(live == 2);
        pending = Edit{.n = 3, .second = [Token new]};
        CHECK(live == 1);
        Edit result = std::move(*pending);
        pending.reset();
        CHECK(live == 1 && result.n == 3 && !result.first && result.second);
    }
    CHECK(live == 0);
    @autoreleasepool {
        Token *token = [Token new];
        auto f = [token]() mutable { Token *t = token; token = nil; return t != nil; };
        static_assert(!std::is_trivially_destructible_v<decltype(f)>);
        auto g = f;
        token = nil;
        CHECK(live == 1 && f() && live == 1 && g() && live == 0);
        Owner owner([Token new]);
        CHECK(live == 1);
    }
    CHECK(live == 0);
    @autoreleasepool {
        std::function<bool()> saved;
        @autoreleasepool {
            Token *t = [Token new];
            saved = capture(t);
        }
        CHECK(live == 1 && saved());
    }
    CHECK(live == 0);
    @autoreleasepool {
        Edit *heap = new Edit{4, [Token new], nil};
        CHECK(live == 1);
        auto f = [x = heap->first](int n) { return x ? n : 0; };
        delete heap;
        CHECK(live == 1 && f(5) == 5);
    }
    CHECK(live == 0);
    return failures;
}
