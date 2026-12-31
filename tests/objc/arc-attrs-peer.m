#import <Foundation/Foundation.h>
#include <stdio.h>
#include <string.h>

extern int peer_live;
int peer_live = 0;

@interface PeerBox : NSObject {
    char _buf[96];
    void *_rw;
}
@property (readonly) const char *innerProp NS_RETURNS_INNER_POINTER;
@property (nonatomic) void *rwInner NS_RETURNS_INNER_POINTER;
- (instancetype)initWithTag:(int)n;
- (const char *)innerMethod NS_RETURNS_INNER_POINTER;
- (id)initFake __attribute__((objc_method_family(none)));
- (void)eatArg:(__attribute__((ns_consumed)) id)arg;
- (void)eatSdkStyle:(id) NS_RELEASES_ARGUMENT arg;
- (void)eatTwo:(id __attribute__((ns_consumed)))a second:(__attribute__((ns_consumed)) id)b;
- (id)replaceSelfWith:(PeerBox *)other NS_REPLACES_RECEIVER;
- (void)consumeSelfOnly __attribute__((ns_consumes_self));
@end

@implementation PeerBox
- (instancetype)initWithTag:(int)n {
    self = [super init];
    if (self) {
        ++peer_live;
        snprintf(_buf, sizeof(_buf), "peer-box-%d-0123456789abcdef", n);
        _rw = _buf;
    }
    return self;
}
- (void)dealloc {
    memset(_buf, 'X', sizeof(_buf) - 1);
    _buf[sizeof(_buf) - 1] = '\0';
    --peer_live;
}
- (const char *)innerProp { return _buf; }
- (void *)rwInner { return _rw; }
- (void)setRwInner:(void *)p { _rw = p; }
- (const char *)innerMethod { return _buf; }
- (id)initFake { return self; }
- (void)eatArg:(__attribute__((ns_consumed)) id)arg { (void)arg; }
- (void)eatSdkStyle:(id) NS_RELEASES_ARGUMENT arg { (void)arg; }
- (void)eatTwo:(id __attribute__((ns_consumed)))a second:(__attribute__((ns_consumed)) id)b { (void)a; (void)b; }
- (id)replaceSelfWith:(PeerBox *)other {
    self = other;
    return self;
}
- (void)consumeSelfOnly { (void)self; }
@end

void clang_consume_c(__attribute__((ns_consumed)) id x) { (void)x; }

// Declarations implemented by hypercc in arc-attrs.m.
@interface HcBox : NSObject
@property (readonly) const char *innerProp NS_RETURNS_INNER_POINTER;
- (instancetype)initWithTag:(int)n;
- (const char *)innerMethod NS_RETURNS_INNER_POINTER;
- (id)initFake __attribute__((objc_method_family(none)));
- (void)eatArg:(__attribute__((ns_consumed)) id)arg;
- (void)eatSdkStyle:(id) NS_RELEASES_ARGUMENT arg;
- (id)replaceSelfWith:(HcBox *)other NS_REPLACES_RECEIVER;
- (void)consumeSelfOnly __attribute__((ns_consumes_self));
@end

@interface HcSub : HcBox
- (id)initFake;
- (const char *)innerSuper NS_RETURNS_INNER_POINTER;
@end

extern void hc_consume_c(__attribute__((ns_consumed)) id x);
extern void hc_consume_c_after(id x __attribute__((ns_consumed)));
extern id hc_consume_and_return(__attribute__((ns_consumed)) id x) NS_RETURNS_RETAINED;
extern int hc_live;

int clang_exercise_hc(void) {
    int fails = 0;
    @autoreleasepool {
        HcBox *a = [[HcBox alloc] initWithTag:10];
        HcBox *b = [[HcBox alloc] initWithTag:11];
        if (hc_live != 2) ++fails;

        id r1 = [a initFake];
        if (r1 != a) ++fails;

        HcSub *sub = [[HcSub alloc] initWithTag:12];
        id r2 = [sub initFake];
        if (r2 != sub) ++fails;

        [a eatArg:b];
        [a eatArg:[[HcBox alloc] initWithTag:13]];
        [a eatSdkStyle:b];
        [a eatSdkStyle:[[HcBox alloc] initWithTag:14]];

        HcBox *nilBox = nil;
        [nilBox eatArg:b];
        [nilBox eatArg:[[HcBox alloc] initWithTag:15]];

        hc_consume_c(b);
        hc_consume_c([[HcBox alloc] initWithTag:16]);
        hc_consume_c_after(b);
        id ret = hc_consume_and_return([[HcBox alloc] initWithTag:17]);
        if (!ret) ++fails;
        ret = nil;

        [a consumeSelfOnly];
        [[[HcBox alloc] initWithTag:18] consumeSelfOnly];

        HcBox *rep = [a replaceSelfWith:b];
        if (rep != b) ++fails;
        rep = nil;

        const char *p1 = [[[HcBox alloc] initWithTag:19] innerProp];
        const char *p2 = [[[HcSub alloc] initWithTag:20] innerSuper];
        if (strcmp(p1, "hc-box-19-0123456789abcdef") != 0) ++fails;
        if (strcmp(p2, "hc-box-20-0123456789abcdef") != 0) ++fails;

        a = nil;
        b = nil;
        sub = nil;
    }
    if (hc_live != 0) ++fails;
    return fails;
}
