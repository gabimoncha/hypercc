#import <Foundation/Foundation.h>

static int trace;

#if __has_feature(objc_arc)
@interface EHProbe : NSObject
@end
@implementation EHProbe
- (void)dealloc { trace = trace * 10 + 7; }
@end
#endif

#ifdef __cplusplus
struct EHGuard {
    ~EHGuard() { trace = trace * 10 + 8; }
};
#endif

__attribute__((noinline)) static void raiseException(int mode)
{
    if (mode == 1) [NSException raise:@"Foundation" format:@"raised"];
    if (mode == 2) @throw @"object";
    if (mode == 3) @throw [NSException exceptionWithName:@"Explicit" reason:@"thrown" userInfo:nil];
}

__attribute__((noinline)) static void mismatch(void)
{
    @try {
        raiseException(2);
    } @catch (NSException *e) {
        trace = -1;
    }
}

static int convert(int mode)
{
    @try {
        trace = trace * 10 + 1;
        raiseException(mode);
        return 10;
    } @catch (__unused NSException *e) {
        trace = trace * 10 + 2;
        if (mode == 3) @throw;
        return [e.reason isEqualToString:@"raised"] ? 20 : -1;
    } @catch (id e) {
        trace = trace * 10 + 3;
        return [e isEqual:@"object"] ? 30 : -1;
    } @finally {
        trace = trace * 10 + 4;
    }
}

static NSString *convertString(id value)
{
    @try {
        return [value uppercaseString];
    } @catch (__unused NSException *e) {
        return nil;
    }
}

int run(void)
{
    @autoreleasepool {
        trace = 0;
        if (convert(0) != 10 || trace != 14) return 1;
        trace = 0;
        if (convert(1) != 20 || trace != 124) return 2;
        trace = 0;
        if (convert(2) != 30 || trace != 134) return 3;
        trace = 0;
        @try {
            convert(3);
            return 4;
        } @catch (NSException *e) {
            if (![e.name isEqualToString:@"Explicit"] || trace != 124) return 5;
        }
        trace = 0;
        @try {
            @try {
                raiseException(2);
            } @finally {
                trace = 1;
            }
        } @catch (...) {
            trace = trace * 10 + 2;
        }
        if (trace != 12) return 6;

        trace = 0;
        @try {
            mismatch();
            return 7;
        } @catch (id) {
            if (trace) return 8;
        }

        @try {
            @try {
                raiseException(1);
            } @catch (NSException *e) {
                trace = 1;
                @throw @"replacement";
            } @finally {
                trace = trace * 10 + 2;
            }
        } @catch (id other) {
            if (![other isEqual:@"replacement"]) return 9;
            trace = trace * 10 + 3;
        }
        if (trace != 123) return 10;

        trace = 0;
        for (int i = 0; i < 3; ++i) {
            @try {
                if (!i) continue;
                break;
            } @finally {
                ++trace;
            }
        }
        if (trace != 2) return 11;

        trace = 0;
        @try {
#ifdef __cplusplus
            EHGuard guard;
#endif
#if __has_feature(objc_arc)
            EHProbe *probe = [EHProbe new];
            if (!probe) return 12;
#endif
            [NSException raise:@"Cleanup" format:@"test"];
        } @catch (NSException *e) {
            trace = trace * 10 + 9;
        }
        int expected = 0;
#if __has_feature(objc_arc)
        expected = 7;
#endif
#ifdef __cplusplus
        expected = expected * 10 + 8;
#endif
        if (trace != expected * 10 + 9) return 13;

        if (![convertString(@"ok") isEqualToString:@"OK"] || convertString(@42) != nil) return 14;
        trace = 0;
        @try {
            @try {
                raiseException(1);
            } @finally {
                trace = 1;
                @throw @"from finally";
            }
        } @catch (id e) {
            if (![e isEqual:@"from finally"]) return 15;
            trace = trace * 10 + 2;
        }
        if (trace != 12) return 16;
    }
    return 0;
}
