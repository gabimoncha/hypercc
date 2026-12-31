#import <Foundation/Foundation.h>
#import <objc/runtime.h>

@protocol SharedEvent <NSObject>
+ (Protocol *)eventProtocol;
- (int)nextValue;
@end

#ifdef EVENT
@interface EVENT : NSObject <SharedEvent>
@end

static int next(void) __attribute__((noinline));

@implementation EVENT
+ (Protocol *)eventProtocol { return @protocol(SharedEvent); }
- (int)nextValue { return next() + 1; }
@end

// Keep the protocol first in __data. Each class must retain its own
// initialized storage even when the linker discards a duplicate protocol.
static int count = 7;
static int next(void) { return ++count; }
#else
@interface FirstEvent : NSObject <SharedEvent>
@end
@interface SecondEvent : NSObject <SharedEvent>
@end

int main(void) {
    @autoreleasepool {
        Protocol *p = @protocol(SharedEvent);
        if (!p || p != objc_getProtocol("SharedEvent")) return 1;
        if ([FirstEvent eventProtocol] != p || [SecondEvent eventProtocol] != p) return 2;
        if (!protocol_getMethodDescription(p, @selector(nextValue), YES, YES).types) return 3;
        FirstEvent *a = [FirstEvent new];
        SecondEvent *b = [SecondEvent new];
        if (![a conformsToProtocol:p] || ![b conformsToProtocol:p]) return 4;
        if ([a nextValue] != 9 || [b nextValue] != 9 || [a nextValue] != 10) return 5;
    }
    return 0;
}
#endif
