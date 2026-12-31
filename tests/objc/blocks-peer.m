// Always compiled by Clang with ARC.
#import <Foundation/Foundation.h>
typedef int (^Op)(int);
typedef struct { double x, y, z; } Point3;
typedef struct { id top, left, bottom, right; } Edges;
typedef struct { id a; } Small;
Edges peer_edges(Edges e, Edges (*rotate)(Edges)) { return rotate(e); }
Small peer_small(Small s, Small (*same)(Small)) { return same(s); }
#ifdef __cplusplus
extern "C" {
#endif
static void smash(int n) { volatile char junk[2048]; for (int i = 0; i < 2048; ++i) junk[i] = (char)n; }
Op peer_multiplier(int n) { return ^(int k) { return n * k; }; }
int peer_blocks(id (*same)(dispatch_block_t), void (*keep)(NSMutableArray *, dispatch_block_t), Op (*adder)(int), Point3 (^scale)(Point3, char, double)) {
    int bad = 0; __block int calls = 0; NSMutableArray *a = [NSMutableArray new]; id kept;
    @autoreleasepool {
        int step = 5; NSString *s = [NSString stringWithFormat:@"a string on the heap %d", step];
        keep(a, ^{ calls += step + (int)s.length; });
        kept = same(^{ calls += 100 * step; });
    }
    smash(0x55);
    ((dispatch_block_t)a[0])(); bad += calls != 27; ((dispatch_block_t)kept)(); bad += calls != 527;
    [a removeAllObjects]; kept = nil;
    bad += adder(3)(4) != 7; Point3 p = scale((Point3){1, 2, 3}, -4, 0.5); bad += p.x != 0.5 || p.y != -8 || p.z != 3.5;
    return bad;
}
#ifdef __cplusplus
}
#endif
