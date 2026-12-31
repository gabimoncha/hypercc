// MIT License, see LICENSE
#include "libcxx-abi.h"

namespace hyper {
static void mix(unsigned long& h, unsigned long v) { h = h * 1099511628211ul + v; }
unsigned long checksum(const Record& r) {
    unsigned long h = 7;
    mix(h, r.tag), mix(h, r.name.size());
    for (char c : r.name) mix(h, c);
    for (int v : r.ids) mix(h, v);
    for (const Point& p : r.points) mix(h, long(p.x * 4 + p.y * 2 + p.z));
    for (const std::string& w : r.words) {
        mix(h, w.size());
        for (char c : w) mix(h, c);
    }
    for (auto& row : r.rows) {
        mix(h, row.size());
        for (short v : row) mix(h, v);
    }
    mix(h, r.flags.size());
    for (bool b : r.flags) mix(h, b);
    if (r.parent) mix(h, checksum(*r.parent));
    if (auto s = r.shape.lock()) mix(h, s->sides);
    mix(h, r.last);
    return h;
}
void fill(Record& r, int seed) {
    r.tag = char('a' + seed % 26);
    r.name = seed % 2 ? "short" : "a name that does not fit into the string object";
    r.ids.assign(seed % 7, seed);
    for (int i = 0; i < seed % 5; ++i) r.points.push_back({float(i), float(seed), 1});
    for (int i = 0; i < seed % 6; ++i) r.words.emplace_back(i * 9, char('a' + i));
    for (int i = 0; i < 3; ++i) r.rows.emplace_back(seed % 4 + i, short(i));
    r.flags.assign(seed * 3, true);
    r.last = seed % 3 == 0;
}
void extend(Record& r, int count) {
    for (int i = 0; i < count; ++i) {
        r.name += char('0' + i % 10);
        r.ids.push_back(i);
        r.ids.insert(r.ids.begin(), -i);
        r.points.push_back({1, 2, float(i)});
        r.words.push_back(r.name);
        r.rows.push_back(std::vector<short>(i % 4, 3));
        r.rows.back().push_back(short(i));
        r.flags.push_back(i % 3 == 0), r.flags.insert(r.flags.begin(), i % 2);
    }
}
void clear(Record& r) {
    r.name.clear();
    r.ids.clear(), r.ids.shrink_to_fit();
    r.points.pop_back();
    r.words.erase(r.words.begin(), r.words.end());
    r.rows = {}, r.flags.clear();
    r.parent.reset(), r.shape.reset();
}
bool same(const std::string& a, const std::string& b) { return a == b; }
int order(const std::string& a, const std::string& b) { return a < b ? -1 : b < a ? 1 : 0; }
void append(std::string& s, const char* text, unsigned long n) { s.append(text, n); }
void grow(std::vector<int>& v, int count) {
    for (int i = 0; i < count; ++i) v.push_back(i);
}
void splice(std::vector<std::string>& v, unsigned long at, const std::string& s) { v.insert(v.begin() + at, s); }
void share(const std::shared_ptr<Track>& from, std::shared_ptr<Track>& to) { to = from; }
void make(std::shared_ptr<Track>& to, int kind, int id, int* gone) {
    if (kind == 0) to = std::make_shared<Track>(id, gone);
    else if (kind == 1) to = std::shared_ptr<Track>(new Track{id, gone});
    else to = std::shared_ptr<Track>(new Track{id, gone}, [](Track* t) { *t->gone += 100, delete t; });
}
void drop(std::shared_ptr<Track>& p) { p.reset(); }
bool revive(const std::weak_ptr<Track>& w, std::shared_ptr<Track>& to) { return bool(to = w.lock()); }
void watch(const std::shared_ptr<Track>& p, std::weak_ptr<Track>& to) { to = p; }
void forget(std::weak_ptr<Track>& w) { w.reset(); }
long owners(const std::shared_ptr<Track>& p) { return p.use_count(); }
void self(Shape& s, std::shared_ptr<Shape>& to) { to = s.shared_from_this(); }
void adopt(std::shared_ptr<Shape>& to, int sides) {
    to = std::make_shared<Shape>();
    to->sides = sides;
}
int churn(const std::shared_ptr<Track>& p, int rounds) {
    int bad = 0;
    for (int i = 0; i < rounds; ++i) {
        std::shared_ptr<Track> copy = p;
        std::weak_ptr<Track> weak = copy;
        bad += weak.lock() != p;
    }
    return bad;
}
void layout(unsigned long* out, unsigned long count) {
    const unsigned long mine[] = {
#define HYPER_VALUE(x) x,
        HYPER_LAYOUT(HYPER_VALUE)
    };
    for (unsigned long i = 0; i < count; ++i) out[i] = i < sizeof mine / 8 ? mine[i] : 0;
}
}  // namespace hyper
