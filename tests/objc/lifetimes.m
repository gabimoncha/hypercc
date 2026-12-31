// Objects must outlive pools, cleanups and the calls that use them.
#import <Foundation/Foundation.h>
static int failures, live;
#define CHECK(...) do { if (!(__VA_ARGS__)) { ++failures; printf("line %d: %s\n", __LINE__, #__VA_ARGS__); } } while (0)
@interface Node : NSObject { @public int _n; }
@property (nonatomic, strong) Node *child;
@property (nonatomic, weak) Node *parent;
@property (nonatomic, copy) NSString *name;
- (int)detach;
@end
@implementation Node
- (instancetype)init { if ((self = [super init])) ++live, _n = 7; return self; }
- (void)dealloc { _n = -1; --live; }
// The parent holds the only strong reference to self.
- (int)detach { self.parent.child = nil; return _n + (int)_name.length; }
- (NSString *)clear { NSString *old = self.name; self.name = nil; return old; }
@end
static Node *make(int n) { Node *x = [Node new]; x->_n = n; return x; }
static NSString *from_pool(int n) { @autoreleasepool { return [NSString stringWithFormat:@"a long string made in a pool %d", n]; } }
static Node *nested_pools(void) { @autoreleasepool { Node *a = make(3); @autoreleasepool { @synchronized(a) { return a; } } } }
static Node *early(int k) { @autoreleasepool { for (int i = 0; i < 3; ++i) { Node *x = make(i); if (i == k) return x; } } return nil; }
static Node *__strong held;
static Node *current(void) { return held; }
static int drop(Node *x) { held = nil; return x->_n; }
static id chosen(BOOL c) { @autoreleasepool { return c ? (id)make(4) : (id)[NSString stringWithFormat:@"another long string %d", 4]; } }
static Node *through_weak(void) { @autoreleasepool { Node *x = make(5); __weak Node *w = x; return w; } }
static Node *(*volatile pointer)(void) = current;
typedef int (^Ask)(void);
#ifndef NO_MIXED_ARMS
// An extension: Clang wants a cast where a block meets another object.
static id either(Ask b, id o) { return b ?: o; }
static id picked(BOOL c, Ask b, id o) { return c ? b : o; }
static id other(BOOL c, Ask b, id o) { return c ? o : b; }
#endif
static Ask counting(Node *n) { return ^{ return n->_n; }; }
@interface Eater : NSObject
- (int)eat:(__attribute__((ns_consumed)) Node *)food with:(Node *)a plus:(Node *)b;
@end
@implementation Eater
- (int)eat:(__attribute__((ns_consumed)) Node *)food with:(Node *)a plus:(Node *)b {
    int (^add)(Node *, Node *) = ^(Node *x, Node *y) { return x->_n + y->_n; };
    int s = food->_n + add(a, b) + add(b, a);
#ifdef __cplusplus
    auto lambda = [&](Node *x, Node *y, Node *z) { return x->_n + y->_n + z->_n; };
    s += lambda(a, b, a) - lambda(b, a, a);
#endif
    return s;
}
@end
// Runs its block after moving everything it shares to the heap.
static id moved(Ask b, id result) { Ask kept = [b copy]; kept(); return result; }
// Leaves nonzero bytes where the next call keeps its locals.
__attribute__((noinline)) static void smear(void) { volatile unsigned char junk[4096]; for (int k = 0; k < 4096; ++k) junk[k] = 0x55; }
__attribute__((noinline)) static int own_initializer(void) {
    int seen = 0, *count = &seen;
    @autoreleasepool {
        id token = moved(^{ *count += token == nil ? 1 : 100; return 0; }, make(41));
        __weak Node *weak = moved(^{ *count += weak == nil ? 1 : 100; return 0; }, token);
        if (((Node *)token)->_n != 41 || weak != token) return -1;
    }
    return seen;
}

int run(void) {
    @autoreleasepool {
        CHECK([from_pool(12) isEqual:@"a long string made in a pool 12"]);
        for (int i = 0; i < 50; ++i) CHECK([from_pool(i) length] >= 29);
        CHECK(nested_pools()->_n == 3 && early(1)->_n == 1 && early(9) == nil && through_weak()->_n == 5);
        CHECK(((Node *)chosen(YES))->_n == 4 && [chosen(NO) hasSuffix:@"4"]);
    }
    CHECK(live == 0);
    @autoreleasepool {
        Node *parent = [Node new]; parent.child = [Node new]; parent.child.parent = parent; parent.child.name = [NSString stringWithFormat:@"%d", 12345];
    }
    @autoreleasepool {
        Node *parent;
        // Drain the setup's pool, so nothing but the property keeps the child.
        @autoreleasepool { parent = [Node new]; Node *c = [Node new]; parent.child = c; c.parent = parent; c.name = [NSString stringWithFormat:@"%d", 1234567]; c = nil; }
        CHECK(live == 2); CHECK([parent.child detach] == 14); CHECK(parent.child == nil && live == 1);
        @autoreleasepool { held = make(8); } CHECK(drop(current()) == 8);
        @autoreleasepool { held = make(9); } CHECK(drop(pointer()) == 9);
        @autoreleasepool { held = make(6); } Node *(^get)(void) = ^{ return held; }; CHECK(drop(get()) == 6);
        parent.name = [NSString stringWithFormat:@"a name long enough for the heap %d", 5]; CHECK([[parent clear] hasSuffix:@"heap 5"] && parent.name == nil);
    }
    CHECK(live == 0);
#ifndef NO_MIXED_ARMS
    // Only the chosen side of a conditional owns a block copy.
    for (int i = 0; i < 3; ++i) @autoreleasepool {
        Node *n = make(21); Ask none = nil;
        NSArray *list = @[none ?: [NSNull null], counting(n) ?: [NSNull null], ^{ return n->_n + 1; } ?: (id)@"x"];
        CHECK(list[0] == [NSNull null] && ((Ask)list[1])() == 21 && ((Ask)list[2])() == 22);
        CHECK([either(nil, @"y") isEqual:@"y"] && ((Ask)either(counting(n), nil))() == 21);
        CHECK([picked(NO, counting(n), @"p") isEqual:@"p"] && ((Ask)picked(YES, ^{ return n->_n; }, @"p"))() == 21);
        CHECK([other(YES, counting(n), @"q") isEqual:@"q"] && ((Ask)other(NO, ^{ return n->_n; }, @"q"))() == 21);
        id a = i ? (id)counting(n) : (id)make(1), b = i ? counting(n) : [NSString stringWithFormat:@"made for this test %d", i], c = i ? make(2) : (id)counting(n);
        CHECK(a && b && c && live >= 1);
    }
    CHECK(live == 0);
#endif
    @autoreleasepool {
        // The block moves the variable before the weak store finds its place.
        __block int calls = 0; __block __weak dispatch_block_t again; dispatch_block_t start;
        again = start = ^{ if (++calls < 4) { dispatch_block_t next = again; if (next) next(); } }; start(); CHECK(calls == 4);
        Node *n = make(31); __block __weak Node *w = nil; w = moved(^{ return w ? 1 : 0; }, n); CHECK(w == n);
        __block Node *s = nil; s = moved(^{ return s ? 1 : 0; }, n); CHECK(s == n);
    }
    CHECK(live == 0);
    for (int i = 0; i < 3; ++i) {
        smear();
        CHECK(own_initializer() == 2 && live == 0);
    }
    @autoreleasepool {
        Node *a = make(1), *b = make(2); Eater *e = [Eater new];
        for (int i = 0; i < 5; ++i) CHECK([e eat:make(10) with:a plus:b] == 16);
        CHECK(a->_n == 1 && b->_n == 2);
    }
    CHECK(live == 0);
    return failures;
}
