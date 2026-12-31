#include "itanium-vtable.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <new>

// Replacing the allocator proves that both sides use the host's operators.
static int live, wide_live;
void* operator new(std::size_t n) { return ++live, std::malloc(n); }
void operator delete(void* p) noexcept { --live, std::free(p); }
void operator delete(void* p, std::size_t) noexcept { --live, std::free(p); }
void* operator new(std::size_t n, std::align_val_t a) {
    return ++wide_live, std::aligned_alloc(std::size_t(a), (n + std::size_t(a) - 1) & ~(std::size_t(a) - 1));
}
void operator delete(void* p, std::align_val_t) noexcept { --wide_live, std::free(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { --wide_live, std::free(p); }

namespace vt {
static char trace[256];
void note(char c) {
    std::size_t n = std::strlen(trace);
    if (n + 1 < sizeof trace) trace[n] = c, trace[n + 1] = 0;
}
Host::Host(int n) : base(n) { note(char('0' + id() % 10)); }
int Host::id() const { return base; }
Host::~Host() { note('H'); }

// A native class derived from a class whose vtable hypercc emitted.
struct Tile final : Square {
    int extra;
    explicit Tile(int n) : Square(n), extra(n + 1) {}
    ~Tile() override { note('T'); }
    int area() const override { return extra * 1000; }
    const char* label() const override { return "tile"; }
    Tile* self() override { return this; }
};
struct Two {
    virtual ~Two() = default;
    long pad = 0;
};
struct Both final : Two, Host {
    Both() : Host(3) {}
    int id() const override { return 77; }
};
Host* peer_host(int n) { return new Host(n); }
Shape* peer_shape(int n) { return new Tile(n); }
Loose* peer_cell(long n) { return new Cell<long>(n); }

static bool traced(const char* want) {
    bool ok = !std::strcmp(trace, want);
    if (!ok) std::fprintf(stderr, "trace %s, expected %s\n", trace, want);
    trace[0] = 0;
    return ok;
}
}

#define CHECK(x) \
    do { \
        if (!(x)) return std::fprintf(stderr, "line %d: %s\n", __LINE__, #x), 1; \
    } while (0)

int main() {
    using namespace vt;
    // A hypercc object: native virtual calls, casts, type information, delete.
    Shape* s = make_square(7);
    CHECK(traced("s9") && live == 1);
    CHECK(s->area() == 49 && s->scale(3) == 19 && !std::strcmp(s->label(), "shape"));
    CHECK(s->scale(5L, -2, 3, true) == 298006 && s->mix(2.0, 1.5f, 9, 4, 3, 2, 1) == 10.0);
    CHECK(s->tag == 's' && s->sides == 4);
    Square* q = dynamic_cast<Square*>(s);
    CHECK(q && q == s && q->small == 'q' && q->side == 7 && q->part.id == 'p' && q->self() == q);
    CHECK(reinterpret_cast<char*>(&q->small) - reinterpret_cast<char*>(q) == 13);
    CHECK(typeid(*s) == typeid(Square) && &type_of(*s) == &typeid(Square) && &type_of_square() == &typeid(Square));
    CHECK(!std::strcmp(typeid(*s).name(), "N2vt6SquareE") && typeid(*s) != typeid(Shape));
    CHECK(type_of_int() == typeid(int) && same_type(type_of(*s), typeid(Square)) && !same_type(type_of(*s), typeid(Shape)));
    CHECK(!dynamic_cast<Tile*>(s));
    CHECK(total(*s) == 53 && measure(s, 2) == 15 + 697003 + 9);
    delete s;
    CHECK(traced("9ps") && live == 0);

    // A native object behind the same interface: hypercc calls and deletes it.
    s = peer_shape(2);
    CHECK(traced("s4") && live == 1);
    CHECK(total(*s) == 3004 && as_square(s) == s && whole(s) == s);
    CHECK(type_of(*s) == typeid(Tile));
    destroy(s);
    CHECK(traced("T4ps") && live == 0);
    destroy(static_cast<Shape*>(nullptr));
    CHECK(!as_square(nullptr) && !whole(nullptr));
    alignas(Tile) char raw[sizeof(Tile)];
    finish(new (raw) Tile(3));
    CHECK(traced("s9T9ps") && live == 0);

    // hypercc derives from a class whose vtable and type_info are native.
    Host* h = make_guest(5);
    CHECK(traced("5") && live == 1);
    CHECK(h->id() == 105 && h->twice() == 210 && as_guest(h) == h && dynamic_cast<Guest*>(h) == h);
    CHECK(typeid(*h) == typeid(Guest) && type_of(h) == typeid(Guest));
    delete h;
    CHECK(traced("gH") && live == 0);
    h = peer_host(8);
    CHECK(!as_guest(h) && type_of(h) == typeid(Host));
    destroy(h);
    CHECK(traced("8H") && live == 0);
    // The deleting destructor adjusts a pointer into a larger native object.
    h = new Both;
    CHECK(type_of(h) == typeid(Both) && !as_guest(h));
    destroy(h);
    CHECK(traced("3H") && live == 0);

    // Weak vtables, an abstract base with an inline destructor, templates
    // and a class with internal linkage.
    Loose* l[] = {make_hidden(4), make_tight(6), make_cell(10), peer_cell(20), new Tight(7)};
    CHECK(live == 5 && l[0]->more() == 13 && l[1]->more() == 7 && l[2]->more() == 19 && l[3]->get() == 28);
    CHECK(typeid(*l[1]) == typeid(Tight) && typeid(*l[2]) == typeid(Cell<long>) && typeid(*l[0]) != typeid(*l[1]));
    CHECK(!std::strcmp(typeid(*l[0]).name(), "N2vt12_GLOBAL__N_16HiddenE"));
    // The high half of a register is undefined for every int argument. Clang
    // expects char and short to be extended to int, so vary those only for l[0].
    for (Loose* p : {l[0], l[2]}) {
        auto pick = reinterpret_cast<long (*)(const Loose*, long, long, long)>((*reinterpret_cast<void***>(p))[4]);
        auto many = reinterpret_cast<int (*)(const Loose*, long, long, long, long, long, long, long)>((*reinterpret_cast<void***>(p))[5]);
        const long high = 0x5a5a5a5a00000000;
        CHECK(pick(p, high | 0xfffffffb, high | 7, high | 9) == p->pick(-5, 7, 9));
        CHECK(p != l[0] || pick(p, high | 0x7bcd00fb, high | 0x7bcd0007, high | 9) == p->pick(-5, 7, 9));
        CHECK(many(p, high | 1, 2, high | 3, high | 4, high | 5, high | 0xfffffffa, 7) == call_many(*p));
    }
    CHECK(call_many(*l[0]) == 68 && call_many(*l[2]) == 16);
    CHECK(dynamic_cast<Cell<long>*>(l[2]) && !dynamic_cast<Tight*>(l[2]) && !as_host(l[1]));
    delete l[0];
    CHECK(traced("hl"));
    delete l[1], delete l[2];
    destroy(l[3]), destroy(l[4]);
    CHECK(traced("llll") && live == 0);

    Wide* w = make_wide();
    CHECK(w->n == 6 && reinterpret_cast<std::uintptr_t>(w) % 64 == 0 && wide_live == 1);
    CHECK(w->pair.first == 'a' && w->pair.second == 1 && w->array[2] == 4 && w->span.size() == 3 && w->span[0] == 2 && w->last == 'z');
    delete w;
    CHECK(traced("w") && wide_live == 0);
    w = new Wide;
    destroy(w);
    CHECK(traced("w") && wide_live == 0 && live == 0);

    CHECK(local_round_trip() == 3600 + 25 + 10);
    CHECK(traced("s5l6ps5ps") && live == 0);
    CHECK(containers(40) == 405 && live == 0);
}
