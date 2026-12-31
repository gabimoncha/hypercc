#import <Foundation/Foundation.h>
#include <memory>
#include <string>
#include <vector>
#define CHECK(...) do { if (!(__VA_ARGS__)) { ++failures; printf("line %d: %s\n", __LINE__, #__VA_ARGS__); } } while (0)
static int failures, alive;
struct Probe { int v = 5; Probe() { ++alive; } Probe(const Probe &o) : v(o.v) { ++alive; } ~Probe() { --alive; } int twice() const { return v * 2; } };
namespace demo { struct Size { float w = 0, h = 0; float area() const { return w * h; } }; enum class Mode : int { A, B }; }
@interface Holder : NSObject { std::vector<int> _items; std::string _text; Probe _probe; demo::Size _size; unsigned _a : 3; unsigned _b : 5; BOOL _c : 1; }
@property (nonatomic, assign) demo::Mode mode;
@property (nonatomic, assign) demo::Size size;
- (std::string &)text;
@property (nonatomic, strong) NSString *name;
- (int)add:(int)n;
- (int)and:(int)a or:(int)b;
- (void)describe:(const std::string &)prefix into:(std::string &)out;
- (const Probe &)probe;
- (void)bits;
- (unsigned)packed;
@end
@implementation Holder
- (int)and:(int)a or:(int)b { return (a and b) ? (a bitor b) : 0; }
- (int)add:(int)n { _items.push_back(n); int s = 0; for (int x : _items) s += x; return s + _probe.v; }
- (void)describe:(const std::string &)prefix into:(std::string &)out { out = prefix + ":" + _text; }
- (const Probe &)probe { return _probe; }
- (std::string &)text { return _text; }
- (void)bits { _a = 5; _b = 17; _c = YES; _b += 1; }
- (unsigned)packed { return _a * 100 + _b + (_c ? 1000 : 0); }
- (int)lambda { auto f = [&](int k) { return k + (int)_items.size() + self.name.length; }; return (int)f(10); }
@end
@interface Holder (More)
- (int)lambda;
@end
template <class T> static NSString *box(T v) { return [NSString stringWithFormat:@"%@", @(v)]; }
static NSString *const kName = @"const";
static std::string global = "dynamic";
extern "C" int run(void) {
  @autoreleasepool {
    Holder *h = [Holder new];
    CHECK([h and:1 or:2] == 3 && [h and:0 or:2] == 0);
    CHECK([h respondsToSelector:@selector(and:or:)]);
    CHECK(alive == 1 && h.probe.twice() == 10);
    CHECK([h add:3] == 8 && [h add:4] == 12);
    h.mode = demo::Mode::B; CHECK(h.mode == demo::Mode::B);
    h.size = demo::Size{2, 3}; CHECK(h.size.area() == 6);
    [h text] = "abc"; CHECK(h.text == "abc" && h.text.size() == 3);
    std::string d; [h describe:std::string("p") into:d]; CHECK(d == "p:abc");
    [h bits]; CHECK([h packed] == 1518);
    h.name = @"four"; CHECK([h lambda] == 16);
    CHECK([box(5) isEqual:@"5"] && [box(1.5) isEqual:@"1.5"] && [box(true) isEqual:@"1"]);
    CHECK(global == "dynamic" && kName.length == 5);
    std::unique_ptr<Probe> p = std::make_unique<Probe>(); CHECK(alive == 2); p.reset(); CHECK(alive == 1);
    NSArray<NSString *> *a = @[@"x", @"y"]; std::vector<std::string> v; for (NSString *s in a) v.push_back(s.UTF8String); CHECK(v.size() == 2 && v[1] == "y");
    if (NSString *s = [NSString stringWithFormat:@"%d", 5]) CHECK(s.length == 1);
    static NSNumber *once = [[NSNumber alloc] initWithInt:77]; CHECK(once.intValue == 77);
    id x = h; Holder *y = (Holder *)x; CHECK(y == h && [y isKindOfClass:Holder.class]);
    NSString *z = h.name ?: @"none"; CHECK(z.length == 4); const char *cs = h.name.UTF8String; CHECK(std::string(cs) == "four");
#if !__has_feature(objc_arc)
    [h release];
#endif
  }
  CHECK(alive == 0);
  return failures;
}
