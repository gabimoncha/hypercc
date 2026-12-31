#import <Foundation/Foundation.h>
@protocol P <NSObject> - (int)need:(NSString *)s; @optional - (void)maybe; @property (nonatomic, copy) NSString *pp; @end
@interface Foo : NSObject <P> { int _a; NSString *_s; __weak id _w; }
@property (nonatomic, strong) NSArray<NSString*> *arr; @property (copy) NSString *pp; @property (nonatomic, assign) CGRect r; @property (class, nonatomic, readonly) int k; @property (nonatomic, weak) id<P> d; @property(nonatomic,getter=isOn) BOOL on;
@end
@implementation Foo
+ (int)k { return 1; } + (void)load {}
- (int)need:(NSString *)s { return _a + (int)s.length; }
- (NSRange)rng:(CGRect)r b:(BOOL)b c:(char)c { return (NSRange){1,2}; }
@end
@implementation NSString (Cat) - (int)zz { return 3; } @end
Protocol *pr(void) { return @protocol(P); }
@interface Bar : Foo { @private NSString *a, *b; int c; __weak id d; char e; id f, g; @public __unsafe_unretained id h; BOOL i; }
@property (readonly, copy) NSString *ro; @property (nonatomic, readonly) id<P, NSCopying> two; @property (nonatomic, setter=put:) unsigned long n; @property char *text; @property (nonatomic) SEL sel; @property (nonatomic, readonly) Class kind; @property (nonatomic) const void *raw;
@end
@interface Bar () <NSCopying> @property (readwrite, copy) NSString *ro; @end
@implementation Bar
@synthesize n = c2; @dynamic text;
- (id)copyWithZone:(NSZone *)z { return self; }
+ (void)load {}
- (unsigned long long)mix:(unsigned short)a q:(long)b r:(float)c s:(const char *)d t:(void (*)(int))e u:(NSRange *)f v:(id *)g { return 0; }
@end
@interface Bar (Extra) <NSCoding> @property (nonatomic, readonly) int extra; @end
@implementation Bar (Extra) - (int)extra { return 1; } - (void)encodeWithCoder:(NSCoder *)c {} - (id)initWithCoder:(NSCoder *)c { return nil; } + (void)load {} @end
@interface A1 : NSObject { int x; Class k; } @end
@implementation A1 @end
@interface A2 : NSObject @property (nonatomic, readonly) Class k; @end
@implementation A2 @end
@interface A3 : NSObject @property (nonatomic, strong) Class k; @end
@implementation A3 @end
@interface A4 : NSObject @property (nonatomic, assign) Class k; @end
@implementation A4 @end
@interface A5 : NSObject @property (nonatomic) Class k; @end
@implementation A5 @end
@interface A6 : NSObject { __strong Class k; } @end
@implementation A6 @end
typedef struct { int a; float b[2]; union { char c; long d; } e; struct { short s; } *f; } Mix;
@protocol Callbacks <NSObject>
- (void)done:(void (^)(NSString *, NSError *))block in:(CGRect)r;
- (int (^)(id<P>, NSArray<NSString *> *))maker:(Mix)m with:(Mix *)p;
+ (void)all:(void (^)(void (^)(BOOL), CGPoint))nested;
@optional
@property (nonatomic, copy) void (^handler)(int, NSDictionary *);
- (const char *)name:(NSError **)e kind:(Class<P>)k;
@end
@interface Uses : NSObject <Callbacks> { Mix _mix; int _grid[3][4]; const char *_c; BOOL _flag : 1; unsigned _bits : 5; int (*_fn)(int); }
@property (nonatomic, copy) int (^block)(NSString *); @property (atomic) Mix mix; @property (nonatomic, copy) void (^handler)(int, NSDictionary *);
@end
@implementation Uses
- (void)done:(void (^)(NSString *, NSError *))block in:(CGRect)r {}
- (int (^)(id<P>, NSArray<NSString *> *))maker:(Mix)m with:(Mix *)p { return nil; }
+ (void)all:(void (^)(void (^)(BOOL), CGPoint))nested {}
@end
