#import <Foundation/Foundation.h>
#import <objc/runtime.h>
static int failures;
#define CHECK(...) do { if (!(__VA_ARGS__)) { ++failures; printf("line %d: %s\n", __LINE__, #__VA_ARGS__); } } while (0)

@protocol Shape <NSObject>
- (double)area;
@optional
- (NSString *)label;
@property (nonatomic, readonly) int sides;
@end
typedef struct { int a, b, c, d, e; } Big;
typedef struct { float x, y; } Pair;

@interface Base : NSObject <Shape> {
  @public int _count;
  @protected NSString *_tag;
}
@property (nonatomic, copy) NSString *name;
@property (nonatomic, assign) int width;
@property double height;
@property (nonatomic, getter=isOn) BOOL on;
@property (nonatomic, readonly) NSInteger total;
@property NSRect frame;
@property (class, nonatomic, readonly) int made;
@property (nonatomic, retain) id thing;
+ (instancetype)make:(int)n;
- (Big)big:(Big)b plus:(int)n;
- (Pair)pair:(Pair)p;
- (NSRange)range:(NSRange)r;
- (int)a:(int)a b:(char)b c:(short)c d:(float)d e:(long)e f:(unsigned char)f;
- (int)sum:(int)n, ...;
@end

static int made;
@implementation Base
@synthesize total = _sum;
+ (int)made { return made; }
+ (instancetype)make:(int)n { Base *b = [[self alloc] init]; b->_count = n; return [b autorelease]; }
- (instancetype)init { if ((self = [super init])) { ++made; _count = 1; self.name = @"none"; } return self; }
- (void)dealloc { --made; [_name release]; [_thing release]; [super dealloc]; }
- (double)area { return self.width * self.height; }
- (Big)big:(Big)b plus:(int)n { b.a += n; b.e += _count; return b; }
- (Pair)pair:(Pair)p { Pair q = {p.y, p.x}; return q; }
- (NSRange)range:(NSRange)r { return NSMakeRange(r.location + 1, r.length * 2); }
- (int)a:(int)a b:(char)b c:(short)c d:(float)d e:(long)e f:(unsigned char)f { return a + b + c + (int)d + (int)e + f; }
- (int)sum:(int)n, ... { va_list ap; va_start(ap, n); int s = 0; for (int i = 0; i < n; ++i) s += va_arg(ap, int); va_end(ap); return s; }
- (void)bump { _count++; _sum += [self hidden]; }
- (int)hidden { return 5; }
- (NSString *)description { return [NSString stringWithFormat:@"<%@ %d %@>", [self class], _count, _name]; }
@end

@interface Derived : Base { char _pad; long _own; }
@property (nonatomic) long own;
@end
@implementation Derived
@synthesize own = _own;
- (double)area { return [super area] + 1; }
+ (int)made { return [super made] + 100; }
- (NSString *)label { return @"derived"; }
@end

@interface NSString (Twice)
- (NSString *)twice;
+ (NSString *)hello;
@end
@implementation NSString (Twice)
- (NSString *)twice { return [self stringByAppendingString:self]; }
+ (NSString *)hello { return @"hello"; }
@end

int run(void) {
  @autoreleasepool {
    Base *b = [Base make:7];
    CHECK(b->_count == 7 && Base.made == 1);
    b.width = 3; b.height = 2.5; b.width += 1; b.width++;
    CHECK(b.width == 5 && b.area == 12.5);
    b.on = YES; CHECK(b.isOn && b.on);
    NSMutableString *s = [NSMutableString stringWithString:@"x"];
    b.name = s; [s appendString:@"y"]; CHECK([b.name isEqualToString:@"x"]);
    b.frame = NSMakeRect(1, 2, 3, 4); CHECK(b.frame.size.width == 3 && b.frame.origin.y == 2);
    [b bump]; [b bump]; CHECK(b.total == 10 && b->_count == 9);
    Big big = {1, 2, 3, 4, 5}; big = [b big:big plus:10]; CHECK(big.a == 11 && big.c == 3 && big.e == 14);
    Pair p = [b pair:(Pair){1.5f, 2.5f}]; CHECK(p.x == 2.5f && p.y == 1.5f);
    CHECK([b range:NSMakeRange(4, 5)].length == 10);
    CHECK([b a:1 b:-2 c:-3 d:4.5f e:5 f:200] == 205);
    CHECK(([b sum:3, 10, 20, 30]) == 60);
    CHECK([[b description] isEqualToString:@"<Base 9 x>"]);
    CHECK([[NSString stringWithFormat:@"%@", b] isEqual:@"<Base 9 x>"]);
    Derived *d = [Derived make:2];
    d.own = 1L << 40; d.width = 2; d.height = 3;
    CHECK(d.own == 1L << 40 && d.area == 7 && [d.name isEqual:@"none"] && Derived.made == 102);
    CHECK([d isKindOfClass:[Base class]] && [[d label] isEqual:@"derived"] && ![b respondsToSelector:@selector(label)]);
    CHECK([Derived superclass] == Base.class && [d class] == Derived.self);
    CHECK([[@"ab" twice] isEqual:@"abab"] && [[NSString hello] isEqual:@"hello"]);
    CHECK([b conformsToProtocol:@protocol(Shape)] && [Base conformsToProtocol:@protocol(NSObject)]);
    b.thing = @[@1, @2]; CHECK([b.thing count] == 2); b.thing = nil;
    [b setValue:@42 forKey:@"width"]; CHECK([[b valueForKey:@"width"] intValue] == 42 && [[b valueForKeyPath:@"name.length"] intValue] == 1);
    CHECK([[b valueForKey:@"frame"] rectValue].size.height == 4);
    int total = 0; for (NSNumber *n in @[@1, @2, @3]) { if (n.intValue == 2) continue; total += n.intValue; } CHECK(total == 4);
    NSMutableDictionary *m = [NSMutableDictionary dictionary]; m[@"k"] = @5; m[@"j"] = @"v"; CHECK([m[@"k"] intValue] == 5 && m.count == 2);
    NSMutableArray *arr = [NSMutableArray arrayWithObjects:@"a", @"b", nil]; arr[1] = @"c"; CHECK([arr[1] isEqual:@"c"] && [arr[0] isEqual:@"a"]);
    @synchronized(b) { total++; }
    CHECK(total == 5);
    struct objc_method_description md = protocol_getMethodDescription(@protocol(Shape), @selector(label), NO, YES);
    CHECK(md.types && !strcmp(md.types, "@16@0:8"));
    printf("%s\n", @encode(Big)); printf("%s\n", @encode(NSRect)); printf("%s %s %s %s\n", @encode(id), @encode(SEL), @encode(char *), @encode(int[3]));
  }
  CHECK(made == 0);
  return failures;
}
