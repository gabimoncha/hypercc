#include "itanium-vtable.hpp"

#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace vt {
// Virtual calls in a constructor and destructor use the class being built.
Shape::Shape(int n) : sides(n), tag('s') { note(label()[0]); }
Shape::~Shape() { note(label()[0]); }
int Shape::scale(int n) { return sides * n; }
long Shape::scale(long a, signed char b, unsigned short c, bool d) { return a + b * 1000L + c * 100000L + d; }
const char* Shape::label() const { return "shape"; }
double Shape::mix(double x, float y, int a, int b, int c, int d, int e) const { return x * y + a - b + c - d + e; }

Square::Square(int n) : Shape(4), small('q'), side(n), part('p') { note(char('0' + area() % 10)); }
Square::~Square() { note(char('0' + area() % 10)); }
int Square::area() const { return side * side; }
int Square::scale(int n) { return Shape::scale(n) + side; }
Square* Square::self() { return this; }

Guest::Guest(int n) : Host(n), part('g') {}
int Guest::id() const { return base + 100; }
Wide::~Wide() { note('w'); }

namespace {
// Internal linkage: no other object can name this class.
struct Hidden : Loose {
    int n;
    Part part{'h'};
    explicit Hidden(int i) : n(i) {}
    int get() const override { return n * 3; }
    long pick(signed char a, unsigned short b, int c) const override { return a * 1000000L + b * 10L + c; }
    int many(int a, long b, int c, int d, int e, int f, long g) const override {
        return a + int(b) * 2 + c * 3 + d * 4 + e * 5 + f * 6 + int(g) * 7;
    }
};
}

Shape* make_square(int n) { return new Square(n); }
Host* make_guest(int n) { return new Guest(n); }
Loose* make_hidden(int n) { return new Hidden(n); }
Loose* make_tight(int n) { return new Tight(n); }
Loose* make_cell(long n) { return new Cell<long>(n); }
Wide* make_wide() { return new Wide; }

int total(const Shape& s) { return s.area() + s.sides; }
int measure(Shape* s, int n) {
    return s->scale(n) + int(s->scale(long(n), -3, 7, true)) + int(s->mix(1.5, 4.0f, 1, 2, 3, 4, 5));
}
void destroy(Shape* p) { delete p; }
void destroy(Host* p) { delete p; }
void destroy(Loose* p) { delete p; }
void destroy(Wide* p) { delete p; }
void finish(Shape* p) { p->~Shape(); }

const std::type_info& type_of(const Shape& s) { return typeid(s); }
const std::type_info& type_of(const Host* h) { return typeid(*h); }
const std::type_info& type_of_square() { return typeid(Square); }
const std::type_info& type_of_int() { return typeid(int); }
bool same_type(const std::type_info& a, const std::type_info& b) { return a == b && a.hash_code() == b.hash_code(); }
Square* as_square(Shape* s) { return dynamic_cast<Square*>(s); }
Guest* as_guest(Host* h) { return dynamic_cast<Guest*>(h); }
Host* as_host(Loose* l) { return dynamic_cast<Host*>(l); }
const void* whole(const Shape* s) { return dynamic_cast<const void*>(s); }

int call_many(const Loose& l) { return l.many(1, 2, 3, 4, 5, -6, 7); }

// Private containers draw on the host heap. The deleter is a code address.
int containers(int n) {
    std::vector<std::string> v;
    for (int i = 0; i < n; ++i) v.push_back("a string long enough for the heap " + std::to_string(n - i));
    std::sort(v.begin(), v.end());
    std::map<std::string, int> m;
    for (const std::string& s : v) ++m[std::string(1, s[0])];
    int freed = 0;
    { std::shared_ptr<int> p(new int(5), [&freed](int* q) { freed = *q, delete q; }); }
    return m["a"] * 10 + freed;
}

int local_round_trip() {
    Square a(5);
    Square b(a);
    Shape* s = &b;
    b.side = 6;
    Tight t(9);
    Loose& l = t;
    return s->area() * 100 + a.area() + l.more();
}
}
