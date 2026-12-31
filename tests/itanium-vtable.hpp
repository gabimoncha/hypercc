#pragma once
#include <array>
#include <span>
#include <typeinfo>
#include <utility>

namespace vt {
// Counts constructor and destructor side effects on both sides.
void note(char);

struct Part {
    char id;
    explicit Part(char c) : id(c) {}
    ~Part() { note(id); }
};

// hypercc owns this vtable: area is pure and label is the key function.
// Overloads interleave with other names, so declaration order matters.
class Shape {
  public:
    explicit Shape(int);
    virtual int area() const = 0;
    virtual int scale(int);
    virtual const char* label() const;
    virtual long scale(long, signed char, unsigned short, bool);
    virtual ~Shape();
    virtual double mix(double, float, int, int, int, int, int) const;
    int sides;
    char tag; // a derived class may use the padding after it
};

class Square : public Shape {
  public:
    explicit Square(int);
    int area() const override;
    int scale(int) override;
    ~Square() override;
    virtual Square* self();
    char small;
    int side;
    Part part;
};

// The peer owns this vtable. hypercc derives from it.
class Host {
  public:
    explicit Host(int);
    virtual int id() const;
    virtual int twice() const { return id() * 2; }
    virtual ~Host();
    int base;
};

class Guest : public Host {
  public:
    explicit Guest(int);
    int id() const override;
    Part part;
};

// Without a key function both objects emit weak definitions. A peer may trap
// in the complete destructor of an abstract class.
struct Loose {
    virtual int get() const = 0;
    virtual int more() const { return get() + 1; }
    virtual ~Loose() { note('l'); }
    virtual long pick(signed char a, unsigned short b, int c) const { return a + b + c; }
    virtual int many(int a, long b, int c, int d, int e, int f, long g) const { return a + int(b) + c + d + e + f + int(g); }
};
struct Tight final : Loose {
    int n;
    explicit Tight(int i) : n(i) {}
    int get() const override { return n; }
};
template <class T> struct Cell : Loose {
    T value;
    explicit Cell(T v) : value(v) {}
    int get() const override { return int(value) + int(sizeof(T)); }
};

struct alignas(64) Wide {
    virtual ~Wide();
    int n = 6;
    std::pair<char, long> pair{'a', 1};
    std::array<short, 3> array{2, 3, 4};
    std::span<const short> span{array};
    char last = 'z';
};

Shape* make_square(int);
Host* make_guest(int);
Loose* make_hidden(int);
Loose* make_tight(int);
Loose* make_cell(long);
Wide* make_wide();
Host* peer_host(int);
Shape* peer_shape(int);
Loose* peer_cell(long);

int total(const Shape&);
int measure(Shape*, int);
void destroy(Shape*);
void destroy(Host*);
void destroy(Loose*);
void destroy(Wide*);
void finish(Shape*);
const std::type_info& type_of(const Shape&);
const std::type_info& type_of(const Host*);
const std::type_info& type_of_square();
const std::type_info& type_of_int();
bool same_type(const std::type_info&, const std::type_info&);
Square* as_square(Shape*);
Guest* as_guest(Host*);
Host* as_host(Loose*);
const void* whole(const Shape*);
int local_round_trip();
int call_many(const Loose&);
int containers(int);
}
