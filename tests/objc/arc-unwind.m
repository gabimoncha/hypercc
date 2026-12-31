#import <Foundation/Foundation.h>

typedef struct { id object; } Small;
static int raises, live, keys;

@interface Target : NSObject {
@public id _object;
}
@property(nonatomic, strong) id name;
@end
@implementation Target
- (instancetype)init { self = [super init]; if (self) ++live; return self; }
- (void)dealloc { --live; }
+ (Target *)child { return [Target new]; }
+ (Target *)receiver { if (raises) @throw @"receiver"; return [Target new]; }
+ (id)value { if (raises) @throw @"value"; return [Target new]; }
+ (NSString *)key { return [NSString stringWithFormat:@"key%d", ++keys]; }
+ (CGRect)rect { if (raises) @throw @"rect"; return CGRectMake(0, 0, 1, 1); }
+ (Small)small { if (raises) @throw @"small"; return (Small){[Target new]}; }
- (void)setFrame:(CGRect)r {}
@end

int run(void) {
    @autoreleasepool {
        NSMutableDictionary *d = [NSMutableDictionary new];
        int catches = 0;
        // First skip initialization, then succeed, then reuse the same
        // storage while raising again. Drain each iteration independently.
        for (int i = 0; i < 3; ++i) {
            raises = i != 1;
            @autoreleasepool {
                @try { [Target child].name = [Target value]; } @catch (id e) { ++catches; }
                @try { [Target child]->_object = [Target value]; } @catch (id e) { ++catches; }
                @try { d[[Target key]] = [Target value]; } @catch (id e) { ++catches; }
                @try { [[Target child] setFrame:[Target rect]]; } @catch (id e) { ++catches; }
                @try { Small s = [Target small]; if (!s.object) return 1; } @catch (id e) { ++catches; }
                // If the receiver throws, the earlier evaluated RHS must be released.
                @try { [Target receiver].name = [Target new]; } @catch (id e) { ++catches; }
                @try { [Target receiver]->_object = [Target new]; } @catch (id e) { ++catches; }
                [d removeAllObjects];
            }
            if (live) return 2;
        }
        if (catches != 14) return 3;
    }
    return live;
}
