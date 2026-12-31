#include "itanium-std.hpp"
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <thread>
#include <typeinfo>

// Tag every block. Storage freed by the wrong allocator, or a C++ object
// taken from malloc, stops the test.
static std::atomic<long> blocks;
void* operator new(size_t n) {
    char* p = static_cast<char*>(std::malloc(n + 16));
    if (!p) std::abort();
    std::memcpy(p, "ITANIUM", 8);
    ++blocks;
    return p + 16;
}
void operator delete(void* p) noexcept {
    if (!p) return;
    char* q = static_cast<char*>(p) - 16;
    if (std::memcmp(q, "ITANIUM", 8)) std::abort();
    std::memset(q, 0, 8);
    --blocks;
    std::free(q);
}
void operator delete(void* p, size_t) noexcept { operator delete(p); }
// Over-aligned storage has its own operators and must not reach the ones above.
static long wide_blocks;
void* operator new(size_t n, std::align_val_t a) {
    void* p = nullptr; // API 24 has no aligned_alloc
    if (posix_memalign(&p, size_t(a), n)) std::abort();
    return ++wide_blocks, p;
}
void operator delete(void* p, std::align_val_t) noexcept { --wide_blocks, std::free(p); }
void operator delete(void* p, size_t, std::align_val_t) noexcept { --wide_blocks, std::free(p); }

namespace layout {
static const size_t table[] = {LAYOUTS};
static int run() {
    int n = sizeof table / sizeof *table, bad = count() != n;
    for (int i = 0; i < n && !bad; ++i)
        if (at(i) != table[i]) std::printf("layout %d: %zu, expected %zu\n", i, at(i), table[i]), bad = 1;
    Bits b{};
    b.a = 5, b.b = -70000, b.c = 3, b.d = 3ul << 30, b.e = 12345;
    if (bits(b) != 5000 - 70000 + 3 + 12345 || b.b != -9 || b.e != 77 || b.a != 5 || b.c != 3 || b.d != 3ul << 30) bad = 1;
    Bits2 c{};
    c.a = -3, c.b = 2, c.z = true;
    if (bits2(c) != -279) bad = 1;
    int back[] = {7, 8};
    Std s{{2, 300}, {1, 2, 3}, std::make_unique<int>(9), {}, {1, 2, 3}, back, 5};
    s.a = 6;
    if (fields(s) != 336 || s.v.size() != 4 || s.v[3] != 8 || *s.u != 55 || s.a != 9) bad = 1;
    return bad;
}
}

static int live;
void lib::count(int change) { live += change; }

namespace {
struct Adder final : lib::Sink {
    int n = 0, calls = 0;
    void take(const std::vector<int>& v, int last) override {
        ++calls;
        if (v.back() == last)
            for (int x : v) n += x;
    }
    int total() const override { return n * 10 + calls; }
};
// Overrides one class whose vtable hypercc owns and extends another.
struct Stone final : lib::Node {
    int mass;
    explicit Stone(int m) : mass(m) { lib::count(1); }
    int weigh() const override { return mass; }
};
struct Twig final : lib::Leaf {
    std::vector<int> more{100};
    using Leaf::Leaf;
    int weigh() const override { return Leaf::weigh() + more[0]; }
};
int digits(int a, int b) { return a * 10 + b; }
long tail(long a, long b, long c, long d, long e, long f, long g, long h, unsigned i) {
    return a + 2 * b + 3 * c + 4 * d + 5 * e + 6 * f + 7 * g + 8 * h + 9l * i;
}
bool leaving;
void left() { leaving = true; }
void leave() { std::_Exit(leaving ? 0 : 90); }
}

int main() {
    using namespace lib;
    if (layout::run()) return 1;
    long base = blocks;
    {
        std::vector<int> v{1, 2, 3};
        if (sum(v) != 6) return 2;
        grow(v, 100);
        v.push_back(5);
        if (v.size() != 104 || v[102] != 102 || sum(v) != 6 + 5250 + 5) return 3;
        v.shrink_to_fit();
        grow(v, 1);
        if (v.back() != 104) return 4;
        std::vector<std::vector<int>> n(1, {9, 9});
        fill(n, 5);
        if (n.size() != 5 || n[0].size() != 0 || n[4] != std::vector<int>(4, 4)) return 5;
        std::vector<int> few{1, 2, 3, 4, 5, 6, 7};
        Adder adder;
        drain(few, adder);
        if (few != std::vector<int>{212}) return 6;
        if (fold({1, 2, 3}, digits) != 123) return 7;
    }
    {
        Items v;
        for (int i = 0; i < 3; ++i) v.emplace_back(i);
        edit(v);
        if (v.size() != 23 || v[0].n != 40 || v[1].n != 19 || v[22].n != 0 || live != 23) return 8;
    }
    if (live) return 9;
    {
        Batch b(10, 4);
        b.append({1, 2});
        std::vector<int>& same = b;
        if (&same != &b.values() || same.size() != 6 || sum(same) != 49) return 10;
        if (b.weigh(1, 2, 3, 4, 5, -6, 4000000000u, 8, -9) != 10 + 1 + 4 + 9 + 16 + 25 - 36 + 28000000000 + 64 - 81) return 11;
        auto p = std::make_unique<Item>(7);
        if (own(p, 8) != 7 || p->n != 8) return 12;
        drop(new Item(3));
        delete make(4);
    }
    if (live) return 13;
    {
        Forest f;
        for (int i = 1; i <= 9; ++i) {
            f.add(std::make_unique<Stone>(i));
            f.add(std::make_unique<Leaf>(std::vector<int>(i, 2)));
        }
        f.nodes.push_back(std::make_unique<Twig>(std::vector<int>{5}));
        if (live != 19 || f.weigh() != 45 + 90 + 45000 + 105 + 1000) return 25;
        if (f.prune(10) != 13 || live != 6 || f.nodes.size() != 6 || f.weigh() != 70 + 35000 + 1105) return 26;
        const Node& kept = *f.nodes[5];
        if (typeid(kept) != typeid(Twig) || !dynamic_cast<Leaf*>(f.nodes[0].get())) return 27;
        std::unique_ptr<Node> last = std::move(f.nodes.back());
        f.nodes.pop_back();
        if (last->data()->at(0) != 5) return 28;
    }
    if (live) return 29;
    if (stored(8, digits) != 830532) return 14;
    if (relay(tail, 4000000000u) != 204 + 36000000000) return 15;
    if (shared(20) != 41 || live) return 16;
    {
        std::vector<layout::Over>* v = aligned(3);
        v->push_back({'y'});
        if (v->size() != 5 || (*v)[3].a != 'z' || reinterpret_cast<uintptr_t>(v->data()) % 32 || !wide_blocks) return 23;
        release(v);
        std::vector<layout::Over>* w = aligned(1);
        delete w;
        if (wide_blocks) return 24;
    }
    if (text(40) != 780 + 70) return 17;
    if (first({4, 5, 6}) != 4) return 18;
    errno = 11;
    if (set_errno(22) != 11 || errno != 22) return 19;
    setenv("ITANIUM_TEST", "host", 1);
    const char* e = environment("ITANIUM_TEST");
    if (!e || std::strcmp(e, "host") || environment("ITANIUM_NONE")) return 20;
    {
        std::vector<std::thread> t;
        for (int i = 0; i < 4; ++i) t.emplace_back([] { bump(20000); });
        for (auto& x : t) x.join();
    }
    if (bumped() != 80000) return 21;
    if (blocks != base) return 22;
    std::atexit(leave);
    at_exit(left);
    return 91;
}
