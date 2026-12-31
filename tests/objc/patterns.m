// Shapes that React Native's own sources use.
#import <Foundation/Foundation.h>
#import <objc/message.h>
static int failures;
#define CHECK(...) do { if (!(__VA_ARGS__)) { ++failures; printf("line %d: %s\n", __LINE__, #__VA_ARGS__); } } while (0)
typedef struct __attribute__((objc_boxable)) Mixed { int a; double b; } Mixed;
typedef struct { char bytes[23]; } OddSize;
@interface NSObject (IndirectResult)
- (OddSize)oddSize;
@end
@interface Base : NSObject
@property (nonatomic, copy) NSString *title;
+ (instancetype)shared;
@end
@interface Base (Category)
@property (nonatomic) int extra;
@end
@interface Next : Base
@property (nonatomic) int extra;
- (int)run;
- (int)add:(int)a :(int)b;
@end
@implementation Base
+ (instancetype)shared { static Base *one; if (!one) one = [self new]; return one; }
- (int)size { return 3; }
@end
@implementation Next
// A superclass category does not provide storage.
- (void)setExtra:(int)extra { _extra = extra * 2; }
- (int)run { return later(4) + helper(self); }
static int helper(Next *n) { return later(1) + n->_extra; }
static int later(int k) { return k * 10; }
typedef int Local;
- (Local)Local:(id)x { return [x intValue]; }
- (int)use { return [self Local:@6]; }
- (int)add:(int)a :(int)b { return a * 10 + b; }
- (NSString *)title { return [super.title stringByAppendingString:@"!"]; }
- (void)setTitle:(NSString *)t { super.title = t; }
- (NSUInteger)length { return [super.title length]; }
@end
int run(void) {
    @autoreleasepool {
        NSObject *absent = nil;
        OddSize result = [absent oddSize];
        for (int i = 0; i < 23; ++i) CHECK(result.bytes[i] == 0);
#ifdef __cplusplus
        int in[] = {1, 2, 3};
        for (auto &x : in) x *= 3;
        CHECK(in[2] == 9);
#endif
        Next *n = [Next new];
        n.extra = 5; CHECK(n.extra == 10 && [n run] == 60 && [n add:3:4] == 34);
        CHECK([[n valueForKey:@"use"] intValue] == 6 && [[Base shared] isKindOfClass:[Base class]] && [Base shared] == [Base shared]);
        n.title = @"t"; CHECK([n.title isEqual:@"t!"] && [[n valueForKey:@"length"] intValue] == 1);
        CHECK(((int (*)(id, SEL, int, int))objc_msgSend)(n, @selector(add::), 1, 2) == 12);
        int (*send)(id, SEL) = (int (*)(id, SEL))objc_msgSend; CHECK(send(n, @selector(run)) == 60);
        Mixed m = {7, 2.5}, back = {0, 0}; NSValue *v = @(m); [v getValue:&back]; CHECK(back.a == 7 && back.b == 2.5);
        int list[] = {[n run], [@"abc" length] > 2 ? 1 : 0, [[n title] hash] != 0}; CHECK(list[0] == 60 && list[1] == 1 && list[2] == 1);
        NSArray *rows = @[[n title]]; NSDictionary *d = @{[n title]: rows}; CHECK([d[[n title]][0] isEqual:@"t!"]);
        CHECK([n isKindOfClass:[Base class]] && [[n title] isEqual:@"t!"] && [[rows firstObject] length] == 2);
        void (^unset)(NSDictionary *event) = nil; CHECK(unset == nil);
    }
    return failures;
}
