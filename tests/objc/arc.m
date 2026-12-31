#import <Foundation/Foundation.h>
static int failures, live, total;
#define CHECK(...) do { if (!(__VA_ARGS__)) { ++failures; printf("line %d: %s\n", __LINE__, #__VA_ARGS__); } } while (0)

@interface T : NSObject { @public int _n; T *_plain; __weak T *_ivarWeak; __unsafe_unretained T *_raw; }
@property (nonatomic, strong) T *next;
@property (strong) T *atomicNext;
@property (nonatomic, weak) T *parent;
@property (nonatomic, copy) NSString *name;
@property (nonatomic, unsafe_unretained) T *loose;
@property (nonatomic, readonly) T *made;
- (instancetype)initWith:(int)n;
+ (T *)with:(int)n;
- (T *)newChild;
- (T *)child;
- (int)n;
@end
@implementation T
- (instancetype)init { return [self initWith:0]; }
- (instancetype)initWith:(int)n { self = [super init]; if (!self) return nil; ++live, ++total; if (n < 0) return nil; _n = n; return self; }
- (void)dealloc { --live; }
+ (T *)with:(int)n { return [[T alloc] initWith:n]; }
- (T *)newChild { T *t = [T with:_n + 1]; t.parent = self; return t; }
- (T *)child { T *t = [self newChild]; self.next = t; return t; }
- (T *)made { return _next; }
- (int)n { return _n; }
- (void)swap { T *a = _next; _next = _atomicNext; _atomicNext = a; }
- (void)set:(T *)t { _plain = t; _plain = t; _ivarWeak = t; _raw = t; }
- (BOOL)fill:(T **)out error:(NSError **)e { if (e) *e = [NSError errorWithDomain:@"d" code:7 userInfo:nil]; if (out) *out = [T with:9]; return NO; }
@end

static __strong T *global;
static T *pick(BOOL c) { return c ? [[T alloc] initWith:1] : [T with:2]; }
__attribute__((ns_returns_retained)) T *made(int n) { return [[T alloc] initWith:n]; }
static T *early(int k) { T *a = [T with:k]; { T *b = [T with:k + 1]; if (k == 1) return b; if (k == 2) return a; } return nil; }
static int loop(int n) { int s = 0; for (int i = 0; i < n; ++i) { T *t = [[T alloc] initWith:i]; if (i % 3 == 0) continue; if (i == 8) break; s += t.n; } return s; }
static int sw(int k) { switch (k) { case 1: { T *t = [T with:1]; return t.n; } case 2: { T *u = [T with:2]; (void)u; break; } default: return -1; } return 20; }
static int go(int k) { int s = 0; again: { T *t = [T with:k]; s += t.n; if (s < 10) goto again; } return s; }
static void param(T *t) { t = nil; t = [T with:3]; t = t; }

int run(void) {
  @autoreleasepool {
    __weak T *w;
    @autoreleasepool { T *a = [[T alloc] initWith:1]; w = a; CHECK(w == a && live == 1); T *b = a; a = nil; CHECK(live == 1 && w == b); }
    CHECK(live == 0 && w == nil);
    @autoreleasepool { T *a = [[T alloc] initWith:1]; T *c = [a child]; CHECK(c.parent == a && a.next == c && a.made == c); a.atomicNext = [T with:5]; [a swap]; CHECK(a.next.n == 5 && a.atomicNext == c); }
    CHECK(live == 0);
    @autoreleasepool { [[T alloc] initWith:1]; [T new]; (void)[[T alloc] initWith:-1]; CHECK([[[T alloc] initWith:3] n] == 3); CHECK(live == 0); }
    CHECK(live == 0);
    @autoreleasepool { T *x = pick(YES), *y = pick(NO); CHECK(x.n == 1 && y.n == 2 && live == 2); x = y = nil; }
    CHECK(live == 0);
    @autoreleasepool { T *x = made(4); CHECK(x.n == 4); made(5); CHECK(live == 1); }
    CHECK(live == 0);
    @autoreleasepool { CHECK(early(1).n == 2 && early(2).n == 2 && early(3) == nil); } CHECK(live == 0); @autoreleasepool { CHECK(loop(12) == 1 + 2 + 4 + 5 + 7); } CHECK(live == 0);
    @autoreleasepool { CHECK(sw(1) == 1 && sw(2) == 20); } CHECK(live == 0);
    @autoreleasepool { CHECK(go(4) == 12); } CHECK(live == 0);
    @autoreleasepool { param([T with:1]); }
    CHECK(live == 0);
    @autoreleasepool { T *t = [T with:1]; [t set:t]; CHECK(t->_plain == t && t->_ivarWeak == t && t->_raw == t); t->_plain = nil; t.loose = t; CHECK(t.loose == t); }
    CHECK(live == 0);
    @autoreleasepool {
      NSError *err; T *out = [T with:1]; T *o = [T with:2]; BOOL ok = [o fill:&out error:&err];
      CHECK(!ok && err.code == 7 && out.n == 9); ok = [o fill:nil error:NULL]; CHECK(!ok);
      NSError *je = nil; id j = [NSJSONSerialization JSONObjectWithData:[@"{bad" dataUsingEncoding:NSUTF8StringEncoding] options:0 error:&je]; CHECK(j == nil && je != nil);
    }
    CHECK(live == 0);
    @autoreleasepool { global = [T with:1]; global = [T with:2]; } CHECK(live == 1 && global.n == 2); global = nil; CHECK(live == 0);
    @autoreleasepool { NSMutableArray *a = [NSMutableArray new]; for (int i = 0; i < 5; ++i) [a addObject:[[T alloc] initWith:i]]; int s = 0; for (T *t in a) { s += t.n; } CHECK(s == 10 && live == 5); [a removeAllObjects]; }
    CHECK(live == 0);
    @autoreleasepool { T *t = [T with:1]; int v = ([T with:1] && [[T alloc] initWith:2] != nil) || [T with:3]; CHECK(v); T *q = t ?: [T with:4]; CHECK(q == t); T *z = ({ T *k = [[T alloc] initWith:6]; k; }); CHECK(z.n == 6); while ([[T alloc] initWith:1].n != 1) {} }
    CHECK(live == 0);
    @autoreleasepool { CFStringRef cf = (__bridge_retained CFStringRef)[[NSMutableString alloc] initWithString:@"abc"]; CHECK(CFGetRetainCount(cf) == 1 && CFStringGetLength(cf) == 3); NSString *s = (__bridge_transfer NSString *)cf; CHECK(s.length == 3); id o = CFBridgingRelease(CFStringCreateWithCString(NULL, "zz", kCFStringEncodingUTF8)); CHECK([o length] == 2); void *p = (__bridge void *)s; CHECK((__bridge id)p == s); }
    @autoreleasepool { dispatch_queue_t q = dispatch_queue_create("x", DISPATCH_QUEUE_SERIAL); CHECK(q != nil && CFGetRetainCount((__bridge CFTypeRef)q) == 1); }
    @autoreleasepool { T *t = [T with:1]; __weak typeof(t) wt = t; __strong typeof(wt) st = wt; CHECK(st == t); t = nil; CHECK(wt != nil); st = nil; }
    CHECK(live == 0);
    @autoreleasepool { T *t = [T with:1]; @synchronized(t) { t = nil; } CHECK(t == nil); id c = [NSString class]; CHECK(c == NSString.class); t = [T with:7]; t.name = [NSString stringWithFormat:@"%d", t.n]; CHECK([t.name isEqual:@"7"]); }
    CHECK(live == 0);
    @autoreleasepool {
      const char *s = [[[NSString alloc] initWithFormat:@"long string %d with extra padding to avoid tagged ptr", 42] UTF8String];
      CHECK(strcmp(s, "long string 42 with extra padding to avoid tagged ptr") == 0);
      NSString *owned = [[NSString alloc] initWithFormat:@"another long string %d for local release check", 99];
      const char *s2 = [owned cStringUsingEncoding:NSUTF8StringEncoding];
      owned = nil;
      CHECK(strcmp(s2, "another long string 99 for local release check") == 0);
      const char *raw = "hypercc-data-bytes";
      const unsigned char *b = (const unsigned char *)[[[NSData alloc] initWithBytes:raw length:18] bytes];
      CHECK(memcmp(b, "hypercc-data-bytes", 18) == 0);
      NSMapTable *mt = [NSMapTable strongToStrongObjectsMapTable];
      [mt setObject:@"v" forKey:@"k"];
      NSFreeMapTable(mt);
      NSFreeMapTable([NSMapTable strongToStrongObjectsMapTable]);
    }
    CHECK(live == 0);
  }
  printf("%d objects\n", total);
  return failures;
}
