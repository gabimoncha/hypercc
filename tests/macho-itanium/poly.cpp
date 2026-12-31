#include "poly.h"
namespace poly {
#ifndef DERIVED
Shape::Shape(int n) : id(n) {}
Shape::~Shape() { id = -1; }
int Shape::kind() const { return 1; }
Shape* Shape::clone() const { return nullptr; }
double Shape::twice() const { return 2 * area(); }
Named::Named(char c) : letter(c) {}
char Named::name() const { return letter; }
Named::~Named() {}
Named* Named::self() { return this; }
Big Named::big(int n) const { return {{n, n + 1, n + 2, letter}}; }
int Bare::only() { return 70; }
void fire(Listener& l, int n) { for (int i = 0; i < n; ++i) l.on(i, &"tick"[i]); }
double total(const Shape* const* list, int n) { double t = 0; while (n--) t += list[n]->area() * list[n]->kind(); return t; }
void destroy(Shape* s) { delete s; }
int only(Bare* b) { return b->only(); }
#else
Square::Square(double s) : Plain{77}, Shape(4), Named('s'), side(s) {}
Square::~Square() {}
double Square::area() const { return side * side; }
Square* Square::clone() const { return new Square(side + 1); }
char Square::name() const { return char(letter + 1); }
Square* Square::self() { return this; }
Big Square::big(int n) const { Big b = Named::big(n); b.v[0] = long(side); return b; }
int Square::extra(float f, Big b) { return int(f) + int(b.v[3]) + int(tag); }
int Cube::deleted = 0;
Cube::~Cube() { ++deleted; }
double Cube::area() const { return 6 * Square::area(); }
int Cube::extra(float f, Big b) { return 1000 + Square::extra(f, b); }
Mixed::Mixed() : Named('m'), m(9) {}
int Mixed::only() { return m; }
Shape* make(double side) { if (side < 0) return new Square(-side); return new Cube(side); }
Named* cross(Shape* s) { return dynamic_cast<Named*>(s); }
Square& strict(Shape& s) { return dynamic_cast<Square&>(s); }
void* whole(Named* n) { return dynamic_cast<void*>(n); }
int late(Inline* p) { return p->value() + (dynamic_cast<Late*>(p) ? 100 : 0); }
Inline* make_late() { return new Late; }
long describe(Named& n) { return n.big(3).v[0] * 100 + n.name(); }
#endif
}
