#import <Foundation/Foundation.h>
static int live;
@interface T : NSObject @end
@implementation T - (instancetype)init { self = [super init]; ++live; return self; } - (void)dealloc { --live; } @end
static T *fileScope = [[T alloc] init];
T *visible = [T new];
static NSArray *list = @[@"a", [NSMutableString stringWithString:@"bb"]];
static T *parens([[T alloc] init]);
static NSString *words[] = {@"focus", @"blur", nil};
static NSString *grid[2][2] = {{@"a", @"b"}, {@"c"}};
static T *local() { static T *s([[T alloc] init]); static NSString *names[] = {@"one", @"two"}; return names[1].length == 3 && words[2] == nil && [grid[1][0] isEqual:@"c"] ? s : nil; }
static T *shared() { static T *s = [[T alloc] init]; return s; }
struct Holder { static T *member, *paren; };
T *Holder::member = [[T alloc] init];
T *Holder::paren([T new]);
struct Raw { __unsafe_unretained id x; };
extern "C" int run(void) { @autoreleasepool { int a = live; T *x = shared(), *y = shared(); int b = live; Raw r{x}; id q = r.x; bool c = false; T *z = c ? x : nil; auto w = x; auto f = [&x] { return x == nil; };
  printf("%d %d %d %d %lu %d\n", a, b, x == y, q == x, (unsigned long)[list[1] length], f()); if (a != 5 || b != 6 || [Holder::member class] != [T class] || [Holder::paren class] != [T class] || !parens || [parens class] != [T class] || local() != local() || [local() class] != [T class] || x != y || [list[1] length] != 2 || z || w != x) return 1; }
  return live == 7 ? 0 : 2; }
