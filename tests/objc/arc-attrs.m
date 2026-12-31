#import <Foundation/Foundation.h>
#include <stdio.h>
#include <string.h>

static int failures = 0;
#define CHECK(...) do { if (!(__VA_ARGS__)) { ++failures; printf("line %d: %s\n", __LINE__, #__VA_ARGS__); } } while (0)

#ifdef __cplusplus
extern "C" {
#endif
extern int peer_live;
extern void clang_consume_c(__attribute__((ns_consumed)) id x);
extern int clang_exercise_hc(void);
int hc_live = 0;
void hc_consume_c(__attribute__((ns_consumed)) id x);
void hc_consume_c_after(id x __attribute__((ns_consumed)));
id hc_consume_and_return(__attribute__((ns_consumed)) id x) NS_RETURNS_RETAINED;
#ifdef __cplusplus
}
#endif

@interface PeerBox : NSObject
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

@protocol HcDecoderProto <NSObject>
- (id)decodeObj:(id) NS_RELEASES_ARGUMENT obj NS_RETURNS_RETAINED;
@end

@interface HcBox : NSObject <HcDecoderProto> {
    char _buf[96];
}
@property (readonly) const char *innerProp NS_RETURNS_INNER_POINTER;
- (instancetype)initWithTag:(int)n;
- (const char *)innerMethod NS_RETURNS_INNER_POINTER;
- (id)initFake __attribute__((objc_method_family(none)));
- (void)eatArg:(__attribute__((ns_consumed)) id)arg;
- (void)eatSdkStyle:(id) NS_RELEASES_ARGUMENT arg;
- (id)replaceSelfWith:(HcBox *)other NS_REPLACES_RECEIVER;
- (void)consumeSelfOnly __attribute__((ns_consumes_self));
- (const char *)consumeAndInner __attribute__((ns_consumes_self)) NS_RETURNS_INNER_POINTER;
- (id)startWithTag:(int)n __attribute__((objc_method_family(init)));
@end

@implementation HcBox
- (instancetype)initWithTag:(int)n {
    self = [super init];
    if (self) {
        ++hc_live;
        snprintf(_buf, sizeof(_buf), "hc-box-%d-0123456789abcdef", n);
    }
    return self;
}
- (const char *)consumeAndInner { return _buf; }
- (id)startWithTag:(int)n {
    return [self initWithTag:n];
}
- (void)dealloc {
    memset(_buf, 'Y', sizeof(_buf) - 1);
    _buf[sizeof(_buf) - 1] = '\0';
    --hc_live;
}
- (const char *)innerProp { return _buf; }
- (const char *)innerMethod { return _buf; }
- (id)initFake { return self; }
- (void)eatArg:(__attribute__((ns_consumed)) id)arg { (void)arg; }
- (void)eatSdkStyle:(id) NS_RELEASES_ARGUMENT arg { (void)arg; }
- (id)replaceSelfWith:(HcBox *)other {
    self = other;
    return self;
}
- (void)consumeSelfOnly { (void)self; }
- (id)decodeObj:(id)obj { return obj; }
- (id)awakeAfterUsingCoder:(NSCoder *)coder {
    (void)coder;
    return self;
}
@end

@interface HcSub : HcBox
- (id)initFake;
- (const char *)innerSuper NS_RETURNS_INNER_POINTER;
@end

@implementation HcSub
- (id)initFake { return self; }
- (const char *)innerSuper { return [super innerMethod]; }
@end

void hc_consume_c(__attribute__((ns_consumed)) id x) { (void)x; }
void hc_consume_c_after(id x __attribute__((ns_consumed))) {
    x = nil;
}
id hc_consume_and_return(__attribute__((ns_consumed)) id x) {
    return x;
}
#ifdef __cplusplus
static void hc_consume_unnamed(__attribute__((ns_consumed)) id) {}
#endif

#ifdef __cplusplus
extern "C"
#endif
int run(void) {
    // 1. Foundation inner-pointer properties & methods
    @autoreleasepool {
        const char *s = [[[NSString alloc] initWithFormat:@"long string %d with extra bytes beyond tagged pointer", 7] UTF8String];
        CHECK(strcmp(s, "long string 7 with extra bytes beyond tagged pointer") == 0);

        const char *sdot = [[NSString alloc] initWithFormat:@"dot property %d with extra bytes beyond tagged pointer", 8].UTF8String;
        CHECK(strcmp(sdot, "dot property 8 with extra bytes beyond tagged pointer") == 0);

        NSString *localStr = [[NSString alloc] initWithFormat:@"local string %d cleared before use beyond tagged ptr", 9];
        const char *sloc = [localStr UTF8String];
        localStr = nil;
        CHECK(strcmp(sloc, "local string 9 cleared before use beyond tagged ptr") == 0);

        const char *scstr = [[[NSString alloc] initWithFormat:@"cStringUsingEncoding %d beyond tagged pointer size", 10]
            cStringUsingEncoding:NSUTF8StringEncoding];
        CHECK(strcmp(scstr, "cStringUsingEncoding 10 beyond tagged pointer size") == 0);

        const char *raw1 = "0123456789abcdef0123456789";
        const void *db = [[[NSData alloc] initWithBytes:raw1 length:26] bytes];
        CHECK(memcmp(db, "0123456789abcdef0123456789", 26) == 0);

        const char *raw2 = "mutable-payload-0123456789";
        NSMutableData *md = [[NSMutableData alloc] initWithBytes:raw2 length:26];
        char *mb = (char *)[md mutableBytes];
        md = nil;
        CHECK(memcmp(mb, "mutable-payload-0123456789", 26) == 0);
    }

    // 2. Inner pointers on Clang-compiled PeerBox (message, dot prop, readwrite prop, weak receiver)
    @autoreleasepool {
        const char *p1 = [[[PeerBox alloc] initWithTag:1] innerProp];
        CHECK(peer_live == 1 && strcmp(p1, "peer-box-1-0123456789abcdef") == 0);

        const char *p2 = [[PeerBox alloc] initWithTag:2].innerProp;
        CHECK(peer_live == 2 && strcmp(p2, "peer-box-2-0123456789abcdef") == 0);

        const char *p3 = [[[PeerBox alloc] initWithTag:3] innerMethod];
        CHECK(peer_live == 3 && strcmp(p3, "peer-box-3-0123456789abcdef") == 0);

        PeerBox *b4 = [[PeerBox alloc] initWithTag:4];
        __weak PeerBox *wb4 = b4;
        const char *p4 = [wb4 innerProp];
        b4 = nil;
        CHECK(peer_live == 4 && strcmp(p4, "peer-box-4-0123456789abcdef") == 0);

        // Readwrite NS_RETURNS_INNER_POINTER property write on temporary must not leak temp!
        int before = peer_live;
        [[PeerBox alloc] initWithTag:5].rwInner = NULL;
        CHECK(peer_live == before);
    }
    CHECK(peer_live == 0);

    // 3. hypercc calling Clang-compiled PeerBox & C function with ns_consumed, ns_consumes_self, objc_method_family(none)
    @autoreleasepool {
        PeerBox *a = [[PeerBox alloc] initWithTag:30];
        PeerBox *b = [[PeerBox alloc] initWithTag:31];
        CHECK(peer_live == 2);

        // objc_method_family(none) on initFake must NOT consume self or return retained
        id r = [a initFake];
        CHECK(r == a && peer_live == 2);
        r = nil;
        CHECK(peer_live == 2);

        // ns_consumed on method params (all 3 placements + nil receiver!)
        [a eatArg:b];
        [a eatArg:[[PeerBox alloc] initWithTag:32]];
        [a eatSdkStyle:b];
        [a eatSdkStyle:[[PeerBox alloc] initWithTag:33]];
        [a eatTwo:b second:[[PeerBox alloc] initWithTag:34]];
        CHECK(peer_live == 2);

        PeerBox *nilPeer = nil;
        [nilPeer eatArg:b];
        [nilPeer eatArg:[[PeerBox alloc] initWithTag:35]];
        [nilPeer eatTwo:[[PeerBox alloc] initWithTag:36] second:[[PeerBox alloc] initWithTag:37]];
        CHECK(peer_live == 2);

        // ns_consumed on Clang C function + Foundation NSFreeMapTable
        clang_consume_c(b);
        clang_consume_c([[PeerBox alloc] initWithTag:38]);
        CHECK(peer_live == 2);

        NSMapTable *mt = [NSMapTable strongToStrongObjectsMapTable];
        [mt setObject:b forKey:@"k"];
        NSFreeMapTable(mt);
        CHECK(peer_live == 2);

        // ns_consumes_self (void and NS_REPLACES_RECEIVER)
        [a consumeSelfOnly];
        [[[PeerBox alloc] initWithTag:39] consumeSelfOnly];
        CHECK(peer_live == 2);

        PeerBox *rep = [a replaceSelfWith:b];
        CHECK(rep == b && peer_live == 2);
        rep = nil;

        PeerBox *repTmp = [[[PeerBox alloc] initWithTag:40] replaceSelfWith:b];
        CHECK(repTmp == b && peer_live == 2);
        repTmp = nil;

        a = nil;
        b = nil;
    }
    CHECK(peer_live == 0);

    // 4. hypercc self-calls: protocol-inherited ns_consumed, NSObject awakeAfterUsingCoder:, objc_method_family(init), super inner ptr
    @autoreleasepool {
        HcBox *x = [[HcBox alloc] startWithTag:50];
        CHECK(hc_live == 1);
        id<HcDecoderProto> dec = x;
        id d1 = [dec decodeObj:[[HcBox alloc] initWithTag:51]];
        CHECK(d1 != nil && hc_live == 2);
        d1 = nil;
        CHECK(hc_live == 1);

        id<HcDecoderProto> nilDec = nil;
        id d2 = [nilDec decodeObj:[[HcBox alloc] initWithTag:52]];
        CHECK(d2 == nil && hc_live == 1);

        id awake = [x awakeAfterUsingCoder:nil];
        CHECK(awake == x && hc_live == 1);
        awake = nil;

        const char *sp = [[[HcSub alloc] initWithTag:53] innerSuper];
        CHECK(strcmp(sp, "hc-box-53-0123456789abcdef") == 0 && hc_live == 2);

        const char *cp = [[[HcBox alloc] initWithTag:54] consumeAndInner];
        CHECK(strcmp(cp, "hc-box-54-0123456789abcdef") == 0 && hc_live == 3);
        const char *cp2 = [x consumeAndInner];
        CHECK(strcmp(cp2, "hc-box-50-0123456789abcdef") == 0 && hc_live == 3);
#ifdef __cplusplus
        hc_consume_unnamed([[HcBox alloc] initWithTag:55]);
        hc_consume_unnamed(x);
        CHECK(hc_live == 3);
#endif

        x = nil;
    }
    CHECK(hc_live == 0);

    // 5. Clang peer calling hypercc-compiled HcBox, HcSub, and C functions
    CHECK(clang_exercise_hc() == 0);
    CHECK(hc_live == 0 && peer_live == 0);

    return failures;
}
