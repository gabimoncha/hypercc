// Copied, stored and shared blocks, checked against a Clang caller.
#import <Foundation/Foundation.h>
#if __has_feature(objc_arc)
#define RELEASE(x) ((void)0)
#define COPY(b) (b)
#else
#define RELEASE(x) [x release]
#define COPY(b) [[b copy] autorelease]
#endif
static int failures, live;
#define CHECK(...) do { if (!(__VA_ARGS__)) { ++failures; printf("line %d: %s\n", __LINE__, #__VA_ARGS__); } } while (0)
typedef int (^Op)(int);
typedef struct { double x, y, z; } Point3;
typedef struct { int a, b; } Pair;
#ifdef __cplusplus
extern "C" {
#endif
extern int peer_blocks(id (*same)(dispatch_block_t), void (*keep)(NSMutableArray *, dispatch_block_t), Op (*adder)(int), Point3 (^scale)(Point3, char, double));
extern Op peer_multiplier(int n);
#ifdef __cplusplus
}
#endif
@interface Thing : NSObject { @public int n; }
@property (nonatomic, copy) Op op;
@property (nonatomic, strong) id any;
- (Op)selfOp;
- (void)apply:(void (NS_NOESCAPE ^)(Thing *))f;
@end
@implementation Thing
- (instancetype)init { if ((self = [super init])) ++live, n = 2; return self; }
- (void)dealloc { --live;
#if !__has_feature(objc_arc)
    [_op release]; [_any release]; [super dealloc];
#endif
}
- (Op)selfOp { return COPY(^(int k) { return n * k; }); }
- (void)apply:(void (NS_NOESCAPE ^)(Thing *))f { f(self); }
@end
#if __has_feature(objc_arc)
static id same(dispatch_block_t b) { return b; }
static void keep(NSMutableArray *a, dispatch_block_t b) { [a addObject:b]; }
#endif
static Op adder(int n) { return COPY(^(int k) { return k + n; }); }
static Op counter(void) { __block int total = 100; return COPY(^(int k) { return total += k; }); }
static int sum(int count, Op f) { int s = 0; for (int i = 0; i < count; ++i) s += f(i); return s; }

int run(void) {
    @autoreleasepool {
#if __has_feature(objc_arc)
        CHECK(peer_blocks(same, keep, adder, ^(Point3 p, char c, double k) { return (Point3){p.x * k, p.y * c, p.z + k}; }) == 0);
#endif
        Op add5 = adder(5), add7 = adder(7); CHECK(add5(1) == 6 && add7(1) == 8 && peer_multiplier(6)(7) == 42);
        Op c1 = counter(), c2 = counter(); CHECK(c1(1) == 101 && c1(2) == 103 && c2(5) == 105 && c1(0) == 103);
        // A shared variable moves to the heap once and stays shared.
        __block int hits = 0; __block Pair pair = {1, 2}; __block long untouched = 9;
        void (^hit)(void) = COPY(^{ hits++; pair.b += hits; }); hits = 10; hit(); hit(); CHECK(hits == 12 && pair.b == 25 && pair.a == 1 && untouched == 9);
        ^{ ^{ hits = 40; }(); hits += 2; }(); CHECK(hits == 42);
        __block Op fact = nil; Op f = ^(int k) { return k < 2 ? 1 : k * fact(k - 1); }; fact = f; CHECK(f(5) == 120);
        fact = nil;
        Point3 (^scale)(Point3, double) = ^(Point3 p, double k) { Point3 r = {p.x * k, p.y * k, p.z * k}; return r; }; Point3 p = scale((Point3){1, 2, 3}, 2); CHECK(p.x == 2 && p.z == 6);
        CHECK(sum(4, ^(int k) { return k * k; }) == 14 && sum(3, add5) == 18);
        int (^many)(int, ...) = ^(int n, ...) { va_list ap; va_start(ap, n); int s = 0; while (n--) s += va_arg(ap, int); va_end(ap); return s; }; CHECK(many(3, 4, 5, 6) == 15);
        dispatch_queue_t q = dispatch_queue_create("blocks", DISPATCH_QUEUE_SERIAL); __block int async = 0; NSString *word = [NSString stringWithFormat:@"%d-long-enough-for-the-heap", 5];
        for (int i = 0; i < 4; ++i) dispatch_async(q, ^{ async += i * (int)word.length; }); dispatch_sync(q, ^{}); CHECK(async == 6 * (int)word.length);
        RELEASE(q);
        __block int found = -1; NSArray *list = @[@"a", @"bb", @"ccc"]; [list enumerateObjectsUsingBlock:^(id o, NSUInteger i, BOOL *stop) { if ([o length] == 2) found = (int)i, *stop = YES; }]; CHECK(found == 1);
        CHECK([[list sortedArrayUsingComparator:^NSComparisonResult(id a, id b) { return [@([b length]) compare:@([a length])]; }][0] isEqual:@"ccc"]);
        CHECK([[list filteredArrayUsingPredicate:[NSPredicate predicateWithBlock:^BOOL(id o, NSDictionary *d) { return [o length] > 1; }]] count] == 2);
        NSString *(^text)(NSString *) = ^(NSString *s) { return [s stringByAppendingString:word]; }; CHECK([text(@"x") hasSuffix:@"heap"]);
    }
    @autoreleasepool {
        Thing *t = [Thing new]; Op op;
#if __has_feature(objc_arc)
        @autoreleasepool { op = [t selfOp]; }
#else
        op = [t selfOp];
#endif
        t->n = 3; CHECK(op(4) == 12);
        t.op = adder(1); CHECK(t.op(1) == 2); int base = 30; t.op = ^(int k) { return k + base; }; CHECK(t.op(1) == 31);
        __block int seen = 0; [t apply:^(Thing *x) { seen = x->n; }]; CHECK(seen == 3);
#if __has_feature(objc_arc)
        // Without ARC these keep a block that is still on the stack.
        int local = 11; t.any = ^{ return local; }; CHECK(((int (^)(void))t.any)() == 11);
        id boxed = ^{ return local + 1; }; NSArray *blocks = @[^{ return local + 2; }, boxed]; NSDictionary *d = @{@"k": ^{ return local + 3; }}; local = 0;
        CHECK(((int (^)(void))boxed)() == 12 && ((int (^)(void))blocks[0])() == 13 && ((int (^)(void))d[@"k"])() == 14);
        __weak Thing *weak = t; int (^peek)(void) = ^{ Thing *s = weak; return s ? s->n : -1; }; CHECK(peek() == 3);
        __block Thing *shared = t; void (^swap)(void) = ^{ shared = [Thing new]; shared->n = 50; }; swap(); CHECK(shared->n == 50 && live == 2); shared = nil; CHECK(live == 1);
        __block __weak Thing *bw = t; void (^look)(void) = ^{ Thing *s = bw; if (s) s->n++; }; look(); CHECK(t->n == 4);
        op = nil; t = nil; CHECK(peek() == -1 && bw == nil && live == 0);
        Thing *owned = [Thing new]; void (^holds)(void) = ^{ owned->n++; }; owned = nil; CHECK(live == 1); holds(); holds = nil; CHECK(live == 0);
        for (int i = 0; i < 3; ++i) { __block Thing *each = [Thing new]; void (^b)(void) = i % 2 ? ^{ each = nil; } : nil; if (b) b(); if (i == 2) continue; }
        CHECK(live == 0);
#else
        [t release];
#endif
    }
    CHECK(live == 0);
    return failures;
}
