#include "poly.h"
#include <cstdio>
#include <typeinfo>
#include <cstring>
using namespace poly;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "failed: %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)
struct Host : Square {
    static int gone;
    Host() : Square(3) {}
    ~Host() override { ++gone; }
    int kind() const override { return 10; }
    char name() const override { return 'h'; }
    Big big(int) const override { return {{42}}; }
};
int Host::gone = 0;
struct Log : Listener { int n = 0; void on(int e, const char* w) override { n += e * 10 + *w; } };
#ifdef BE_RUNNER
int run() {
#else
int main() {
#endif
    Square q(2);
    static_assert(sizeof(Square) == 48 && sizeof(Mixed) == 24);
    CHECK((char*)static_cast<Plain*>(&q) - (char*)&q == 16 && q.tag == 77 && q.id == 4 && q.letter == 's');
    Shape* s = &q;
    Named* n = &q;
    CHECK(s->area() == 4 && s->twice() == 8 && s->kind() == 1 && n->name() == 't' && n->self() == static_cast<Named*>(&q));
    CHECK(n->big(5).v[0] == 2 && n->big(5).v[3] == 's' && q.extra(2, {{0, 0, 0, 5}}) == 84);
    Shape* c = s->clone();
    CHECK(c && c->area() == 9);
    destroy(c);
    Shape* cube = make(2);
    CHECK(cube->area() == 24 && static_cast<Square*>(cube)->extra(1, {{0, 0, 0, 1}}) == 1079);
    CHECK(!std::strcmp(typeid(*cube).name(), "N4poly4CubeE") && typeid(*cube) == typeid(Cube));
    const Shape* list[] = {&q, cube};
    CHECK(total(list, 2) == 28);
    CHECK(cross(cube) == static_cast<Named*>(static_cast<Cube*>(cube)) && whole(cross(cube)) == cube && &strict(*cube) == cube);
    delete cross(cube);
    CHECK(Cube::deleted == 1 && !cross(nullptr));
    {
        Host h;
        const Shape* one = &h;
        CHECK(total(&one, 1) == 90 && describe(h) == 4200 + 'h');
        destroy(new Host);
    }
    CHECK(Host::gone == 2);
    Late l;
    Inline i, *p = make_late();
    CHECK(late(&l) == 106 && late(&i) == 5 && late(p) == 106 && dynamic_cast<Late*>(p) && p->value() == 6);
    delete p;
    Mixed* m = new Mixed;
    CHECK(only(m) == 9 && m->name() == 'm' && dynamic_cast<Bare*>(static_cast<Named*>(m)) == m);
    delete static_cast<Named*>(m);
    Bare b;
    CHECK(only(&b) == 70);
    Log log;
    fire(log, 3);
    CHECK(log.n == 30 + 't' + 'i' + 'c');
    return 0;
}
