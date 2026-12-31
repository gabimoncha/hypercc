#pragma once
#include <cstddef>
namespace geo {
struct Point { float x, y; };
struct Rect { Point origin; float w, h; };
struct Triple { double a, b, c; };
struct Small { int a; short b; char c; };
struct Odd { char bytes[11]; };
struct Pair64 { long a; double b; };
struct Large { long v[5]; };
struct Empty {};
enum class Mode : unsigned char { Off, On = 200 };
struct Tracked {
    int v;
    static int live;
    explicit Tracked(int n);
    Tracked(const Tracked& o);
    ~Tracked();
};
class Counter {
    int n_;
    Tracked t_;

  public:
    static int total;
    explicit Counter(int n);
    Counter(int n, const char* tag);
    ~Counter();
    int add(int d);
    int add(double d) const;
    int value() const;
    Counter& operator+=(int d);
    static long scale(long v, signed char s, unsigned short u, bool neg);
    operator bool() const;
};
Point flip(Point p);
Rect inset(Rect r, float by);
Triple rotate(Triple t, int n);
Small bump(Small s, Mode m);
Odd reverse(Odd o, int n);
Pair64 mix(Pair64 p, Empty, long k);
Large sum(Large a, const Large& b);
Tracked twice(Tracked t);
double spill(int a, long b, short c, float d, Point p, long e, long f, long g, signed char h, bool i, short j, Small k,
             float l, double m, Rect n, float o, Pair64 q, long r, Point s, float t);
namespace detail { inline namespace v2 { int depth(const Point* const* p, int (&row)[3], const char*& s); } }
}
extern const double table[3];
extern int shared;
int apply(int (*fn)(geo::Small, float), geo::Small s, float f);
geo::Point apply(geo::Point (*fn)(geo::Point, void*), geo::Point p, void* ctx);
namespace geo { extern int origin_count; extern const char* const label; }
