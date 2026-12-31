#include "basic.h"
#include <cstdio>
#include <cstring>
using namespace geo;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "failed: %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)
static int cb(Small s, float f) { return s.a * 100 + s.b * 10 + s.c + int(f); }
static Point cb2(Point p, void* ctx) { return {p.x + *static_cast<float*>(ctx), p.y}; }
#ifdef BE_RUNNER
int run() {
#else
int main() {
#endif
    Point p = flip({1, 2});
    CHECK(p.x == 2 && p.y == 1);
    Rect r = inset({{1, 2}, 10, 20}, 1);
    CHECK(r.origin.x == 2 && r.origin.y == 3 && r.w == 8 && r.h == 18);
    Triple t = rotate({1, 2, 3}, 2);
    CHECK(t.a == 3 && t.b == 1 && t.c == 2);
    Small s = bump({1, 2, 3}, Mode::On);
    CHECK(s.a == 201 && s.b == 1 && s.c == 4);
    Odd o;
    std::memcpy(o.bytes, "abcdefghijk", 11);
    o = reverse(o, 11);
    CHECK(!std::memcmp(o.bytes, "kjihgfedcba", 11));
    Pair64 q = mix({3, 9.0}, {}, 3);
    CHECK(q.a == 9 && q.b == 3.0);
    Large a{{1, 2, 3, 4, 5}}, b{{10, 20, 30, 40, 50}};
    a = sum(a, b);
    CHECK(a.v[0] == 11 && a.v[4] == 55);
    {
        Tracked x(5), y = twice(x);
        CHECK(y.v == 12 && Tracked::live == 2);
    }
    CHECK(Tracked::live == 0);
    {
        Counter c(3), d(1, "a");
        CHECK(Counter::total == 10 && c.add(4) == 7 && static_cast<const Counter&>(c).add(1.5) == 10 && c.value() == 13 && bool(c));
        CHECK((c += 2).value() == 15 && d.value() == 1 + 'a' + 1);
        CHECK(Counter::scale(10, -3, 65535, true) == 30 + 65535);
    }
    CHECK(Counter::total == 10 - 9 - 98 && Tracked::live == 0);
    double got = spill(1, 2, -3, 4, {5, 6}, 7, 8, 9, -10, true, -12, {13, 14, 15}, 16, 17, {{18, 19}, 20, 21}, 22, {23, 24}, 25, {26, 27}, 28);
    double want = 1 + 4 - 9 + 16 + 25 + 36 + 49 + 64 + 81 - 100 + 11 - 144;
    for (int i = 13; i <= 28; ++i) want += i * i;
    CHECK(got == want);
    const Point* pp = &p;
    int row[3] = {};
    const char* text = "xyz";
    CHECK(detail::depth(&pp, row, text) == 'y' && row[1] == 2 && !std::strcmp(text, "yz"));
    CHECK(table[1] == 2.5 && shared == 41);
    shared = 1;
    CHECK(++origin_count == 7 && !std::strcmp(label, "geo"));
    CHECK(apply(cb, {1, 2, 3}, 4.0f) == 128);
    float by = 10;
    Point z = apply(cb2, {1, 2}, &by);
    CHECK(z.x == 12 && z.y == 1);
    return 0;
}
