#import <Foundation/Foundation.h>
static int live, failures;
#define CHECK(...) do { if (!(__VA_ARGS__)) { ++failures; printf("line %d: %s\n", __LINE__, #__VA_ARGS__); } } while (0)
typedef struct { id top, left, bottom, right; } Edges;
typedef struct { id a; } Small;
extern Edges peer_edges(Edges, Edges (*)(Edges));
extern Small peer_small(Small, Small (*)(Small));

@interface Token : NSObject
+ (Edges)edges;
@end
@implementation Token
- (instancetype)init { self = [super init]; if (self) ++live; return self; }
- (void)dealloc { --live; }
+ (Edges)edges {
    Token *x = [self new];
    return (Edges){x, x, [self new], nil};
}
@end

static Edges rotate(Edges e) {
    e = (Edges){.top = e.bottom, .right = e.left};
    return e;
}
static Small same(Small s) { return s; }
static int (^capture(Edges e))(void) {
    return ^{ return e.top != nil && e.left == e.top && e.bottom != nil; };
}
int run(void) {
    CHECK(strcmp(__FILE_NAME__, "records.m") == 0);
    @autoreleasepool {
        Edges e = [Token edges];
        CHECK(live == 2 && e.top == e.left && !e.right);
        Edges copy;
        CHECK(!copy.left && !copy.right);
        copy = e;
        e = e;
        e.top = e.left = e.bottom = nil;
        CHECK(live == 2);
        const Edges r = rotate(copy);
        CHECK(r.top == copy.bottom && r.right == copy.left && !r.bottom);
        Edges s = peer_edges(copy, rotate);
        CHECK(s.top == r.top && s.right == r.right && !s.left);
    }
    CHECK(live == 0);
    @autoreleasepool {
        Token *x = [Token new];
        Edges e = {x, nil, nil, nil};
        x = nil;
        CHECK(live == 1 && e.top && !e.left);
        Edges *p = &e;
        *p = (Edges){.right = p->top};
        CHECK(!e.top && e.right && live == 1);
        e.right = nil;
        CHECK(live == 1);
    }
    CHECK(live == 0);
    for (int i = 0; i < 4; ++i) {
        Edges *p = (i & 1) ? &(Edges){[Token new]} : NULL;
        CHECK(live == (i & 1));
        if (p) CHECK(p->top && !p->left);
    }
    CHECK(live == 0);
    @autoreleasepool {
        Small s = {[Token new]};
        Small t = peer_small(s, same);
        CHECK(t.a == s.a && live == 1);
        s.a = nil;
        CHECK(live == 1);
    }
    CHECK(live == 0);
    @autoreleasepool {
        int (^b)(void);
        @autoreleasepool { b = capture([Token edges]); }
        CHECK(live == 2 && b());
        b = nil;
        CHECK(live == 0);
    }
    return failures;
}
