// MIT License, see LICENSE
// The Clang half: plain C++ calls through natively mangled names, NDK libc++.
#include "libcxx-abi.h"
#include <malloc.h>
#include <pthread.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace hyper;
static int failed;
#define CHECK(x) ((x) ? void() : (++failed, void(std::printf("FAIL %s:%d %s\n", __func__, __LINE__, #x))))

// The same arithmetic as the hypercc half, compiled against libc++.
static void mix(unsigned long& h, unsigned long v) { h = h * 1099511628211ul + v; }
static unsigned long expected(const Record& r) {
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
    if (r.parent) mix(h, expected(*r.parent));
    if (auto s = r.shape.lock()) mix(h, s->sides);
    mix(h, r.last);
    return h;
}
static void layouts() {
    static const char* const names[] = {
#define HYPER_NAME(x) #x,
        HYPER_LAYOUT(HYPER_NAME)
    };
    const unsigned long clang[] = {
#define HYPER_VALUE(x) x,
        HYPER_LAYOUT(HYPER_VALUE)
    };
    constexpr unsigned long n = sizeof clang / sizeof *clang;
    unsigned long hyper[n];
    layout(hyper, n);
    for (unsigned long i = 0; i < n; ++i) {
        std::printf("%-44s clang %3lu hypercc %3lu%s\n", names[i], clang[i], hyper[i], clang[i] == hyper[i] ? "" : "  DIFFERENT");
        failed += clang[i] != hyper[i];
    }
}
static void records() {
    for (int seed = 0; seed < 60; ++seed) {
        auto parent = std::make_shared<Record>();
        parent->name = "made by clang";
        parent->ids = {1, 2, 3};
        parent->tag = 'p', parent->last = true;
        auto shape = std::make_shared<Shape>();
        shape->sides = seed;
        Record r{};
        fill(r, seed);
        r.parent = parent, r.shape = shape;
        CHECK(checksum(r) == expected(r));
        CHECK(r.ids.size() == size_t(seed % 7) && r.rows.size() == 3);
        // Clang grows what hypercc allocated, then the other way round.
        for (int i = 0; i < 20; ++i) r.ids.push_back(i), r.words.push_back(std::string(i * 3, 'q')), r.name += "xy", r.flags.push_back(i & 1);
        r.points.push_back({1, 1, 1});
        CHECK(checksum(r) == expected(r));
        extend(r, 25);
        CHECK(checksum(r) == expected(r));
        CHECK(r.ids[0] == -24 && r.ids.back() == 24);
        Record copy = r;
        CHECK(checksum(copy) == checksum(r));
        const size_t points = r.points.size();
        clear(r);
        CHECK(r.name.empty() && r.ids.empty() && r.ids.data() == nullptr && r.words.empty() && r.rows.empty() && r.flags.empty());
        CHECK(r.points.size() == points - 1 && !r.parent && r.shape.expired());
        CHECK(parent.use_count() == 2);
    }
}
static void strings() {
    // A short libc++ string keeps old bytes behind its end. They are no part of the value.
    alignas(std::string) unsigned char raw[2][sizeof(std::string)];
    std::memset(raw[0], 0xff, sizeof raw[0]), std::memset(raw[1], 0x33, sizeof raw[1]);
    auto* a = new (raw[0]) std::string("tail");
    auto* b = new (raw[1]) std::string("a longer one, 21 byte");
    *b = "tail";
    CHECK(*a == *b && same(*a, *b) && order(*a, *b) == 0);
    b->back() = 'm';
    CHECK(!same(*a, *b) && order(*a, *b) < 0 && order(*b, *a) > 0);
    std::destroy_at(a), std::destroy_at(b);
    for (size_t n = 0; n < 70; ++n) {
        std::string s(n, 'k'), t;
        append(t, s.data(), n);
        CHECK(t == s && same(s, t) && t.size() == n && t.capacity() >= n && !t.c_str()[n]);
        append(t, "0123456789", 10);
        CHECK(t == s + "0123456789");
        append(t, t.data(), t.size());
        CHECK(t.size() == 2 * (n + 10) && t.compare(n + 10, std::string::npos, s + "0123456789") == 0);
        t.shrink_to_fit(), t.reserve(200);
        append(t, "!", 1);
        CHECK(t.back() == '!' && t.capacity() >= 200);
        CHECK(order(s, t) == (s < t ? -1 : 1));
    }
    std::vector<std::string> v{"a", "b"};
    for (int i = 0; i < 20; ++i) splice(v, v.size() / 2, v.front());
    CHECK(v.size() == 22 && v[0] == "a" && v[21] == "b" && v[10] == "a");
}
static void vectors() {
    std::vector<int> v;
    grow(v, 1000);
    CHECK(v.size() == 1000 && v.capacity() >= 1000 && v[999] == 999);
    v.resize(3), v.shrink_to_fit(), v.insert(v.end(), 4, 9);
    grow(v, 5);
    CHECK((v == std::vector<int>{0, 1, 2, 9, 9, 9, 9, 0, 1, 2, 3, 4}));
}
static void ownership() {
    for (int kind = 0; kind < 3; ++kind) {
        const int cost = kind == 2 ? 101 : 1;
        int gone = 0;
        // Made by hypercc, last owner released by Clang.
        std::shared_ptr<Track> p, q;
        make(p, kind, 5, &gone);
        CHECK(p && p->id == 5 && p.use_count() == 1 && owners(p) == 1);
        std::weak_ptr<Track> w = p;
        q = p;
        CHECK(owners(p) == 2 && p.use_count() == 2);
        p.reset(), q.reset();
        CHECK(gone == cost && w.expired() && !w.lock() && !revive(w, p));
        forget(w);
        // Made by hypercc, released there while Clang still holds a weak reference.
        make(p, kind, 6, &gone), w = p;
        CHECK(revive(w, q) && q == p && p.use_count() == 2);
        drop(q), drop(p);
        CHECK(gone == 2 * cost && w.use_count() == 0);
    }
    for (int kind = 0; kind < 3; ++kind) {
        int gone = 0;
        // Made by Clang, last owner released by hypercc.
        std::shared_ptr<Track> p, q;
        if (kind == 0) {
            p = std::make_shared<Track>(Track{1, &gone});
            gone = 0;  // the temporary
        }
        else if (kind == 1) p.reset(new Track{1, &gone});
        else p.reset(new Track{1, &gone}, [&gone](Track* t) { gone += 10, delete t; });
        std::weak_ptr<Track> w;
        watch(p, w);
        share(p, q);
        CHECK(owners(q) == 2 && q.use_count() == 2 && w.lock() == p);
        p.reset();
        drop(q);
        CHECK(!q && gone == (kind == 2 ? 11 : 1) && w.expired());
        forget(w);
    }
    int gone = 0;
    auto part = std::make_shared<std::pair<long, Track>>(9, Track{4, &gone});
    gone = 0;
    std::shared_ptr<Track> alias(part, &part->second), other;
    share(alias, other), part.reset(), drop(alias);
    CHECK(other->id == 4 && !gone);
    drop(other);
    CHECK(gone == 1);
}
static void own_self() {
    auto made_here = std::make_shared<Shape>();
    std::shared_ptr<Shape> p, q;
    self(*made_here, p);
    CHECK(p == made_here && p.use_count() == 2);
    adopt(q, 8);
    CHECK(q->sides == 8 && q->shared_from_this() == q);
    CHECK(q.use_count() == 1);
    self(*q, p);
    CHECK(p == q && made_here.use_count() == 1);
}
static std::shared_ptr<Track> common;
static void* worker(void* side) {
    int bad = 0;
    if (side) bad = churn(common, 100000);
    else
        for (int i = 0; i < 100000; ++i) {
            auto copy = common;
            std::weak_ptr<Track> weak = copy;
            bad += weak.lock() != common;
        }
    return reinterpret_cast<void*>(long(bad));
}
static void threads() {
    int gone = 0;
    make(common, 0, 1, &gone);
    pthread_t t[4];
    for (long i = 0; i < 4; ++i) CHECK(!pthread_create(&t[i], nullptr, worker, reinterpret_cast<void*>(i & 1)));
    for (pthread_t i : t) {
        void* bad;
        CHECK(!pthread_join(i, &bad) && !bad);
    }
    CHECK(common.use_count() == 1 && !gone);
    common.reset();
    CHECK(gone == 1);
}
static long balance;
extern "C" {
void* __real_malloc(size_t);
void __real_free(void*);
void* __wrap_malloc(size_t n) { __atomic_add_fetch(&balance, 1, __ATOMIC_RELAXED); return __real_malloc(n); }
void __wrap_free(void* p) {
    if (!p) return;
    __atomic_sub_fetch(&balance, 1, __ATOMIC_RELAXED);
    std::memset(p, 0xa5, malloc_usable_size(p));  // a stale reference is visible
    __real_free(p);
}
}
int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    layouts();
    const long before = balance;
    records(), strings(), vectors(), ownership(), own_self(), threads();
    CHECK(balance == before);
    std::printf("%s: %d failures, %ld blocks leaked\n", failed ? "FAILED" : "PASS", failed, balance - before);
    return failed != 0;
}
