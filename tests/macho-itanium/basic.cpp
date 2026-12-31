#include "basic.h"
namespace geo {
#ifdef TRACKED
int Tracked::live = 0;
Tracked::Tracked(int n) : v(n) { ++live; }
Tracked::Tracked(const Tracked& o) : v(o.v + 1) { ++live; }
Tracked::~Tracked() { --live; }
#else
int Counter::total = 7;
Counter::Counter(int n) : n_(n), t_(n * 2) { total += n; }
Counter::Counter(int n, const char* tag) : n_(n + tag[0]), t_(1) {}
Counter::~Counter() { total -= n_; }
int Counter::add(int d) { return n_ += d; }
int Counter::add(double d) const { return n_ + int(d * 2); }
int Counter::value() const { return n_ + t_.v; }
Counter& Counter::operator+=(int d) { n_ += d; return *this; }
Counter::operator bool() const { return n_ != 0; }
long Counter::scale(long v, signed char s, unsigned short u, bool neg) { return (neg ? -1 : 1) * v * s + u; }
Point flip(Point p) { return {p.y, p.x}; }
Rect inset(Rect r, float by) { return {{r.origin.x + by, r.origin.y + by}, r.w - 2 * by, r.h - 2 * by}; }
Triple rotate(Triple t, int n) { while (n--) t = {t.b, t.c, t.a}; return t; }
Small bump(Small s, Mode m) { return {s.a + int(m), short(s.b - 1), char(s.c + 1)}; }
Odd reverse(Odd o, int n) { Odd r = o; for (int i = 0; i < n; ++i) r.bytes[i] = o.bytes[n - 1 - i]; return r; }
Pair64 mix(Pair64 p, Empty, long k) { return {p.a * k, p.b / double(k)}; }
Large sum(Large a, const Large& b) { for (int i = 0; i < 5; ++i) a.v[i] += b.v[i]; return a; }
Tracked twice(Tracked t) { Tracked r(t.v * 2); return r; }
double spill(int a, long b, short c, float d, Point p, long e, long f, long g, signed char h, bool i, short j, Small k,
             float l, double m, Rect n, float o, Pair64 q, long r, Point s, float t) {
    return a + 2.0 * b + 3 * c + 4 * d + 5 * p.x + 6 * p.y + 7 * e + 8 * f + 9 * g + 10 * h + 11 * i + 12 * j + 13 * k.a + 14 * k.b
         + 15 * k.c + 16 * l + 17 * m + 18 * n.origin.x + 19 * n.origin.y + 20 * n.w + 21 * n.h + 22 * o + 23 * q.a + 24 * q.b
         + 25 * r + 26 * s.x + 27 * s.y + 28 * t;
}
namespace detail { inline namespace v2 {
int depth(const Point* const* p, int (&row)[3], const char*& s) { row[1] = int((*p)->x); return *++s; }
} }
#endif
}
#ifndef TRACKED
extern const double table[3] = {1.5, 2.5, 3.5};
int shared = 41;
int geo::origin_count = 6;
const char* const geo::label = "geo";
int apply(int (*fn)(geo::Small, float), geo::Small s, float f) { return fn(s, f) + shared; }
geo::Point apply(geo::Point (*fn)(geo::Point, void*), geo::Point p, void* ctx) { return fn(geo::flip(p), ctx); }
#endif
