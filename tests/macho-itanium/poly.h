#pragma once
namespace poly {
struct Plain { long tag; };
struct Shape {
    int id;
    explicit Shape(int n);
    virtual ~Shape();
    virtual double area() const = 0;
    virtual int kind() const;
    virtual Shape* clone() const;
    double twice() const;
};
struct Named {
    char letter;
    explicit Named(char c);
    virtual char name() const;
    virtual ~Named();
    virtual Named* self();
    virtual struct Big big(int n) const;
};
struct Big { long v[4]; };
// The primary base is Shape although Plain comes first.
struct Square : Plain, Shape, Named {
    double side;
    explicit Square(double s);
    ~Square() override;
    double area() const override;
    Square* clone() const override;
    char name() const override;
    Square* self() override;
    Big big(int n) const override;
    virtual int extra(float f, Big b);
};
struct Cube : Square {
    static int deleted;
    explicit Cube(double s) : Square(s) {}
    ~Cube() override;
    double area() const override;
    int extra(float f, Big b) override;
};
struct Inline {  // No key function: every file has its own table.
    virtual ~Inline() {}
    virtual int value() { return 5; }
};
struct Late : Inline { int value() override { return 6; } };
// Virtual destructor only in the second base.
struct Bare { virtual int only(); };
struct Mixed : Bare, Named { int m; Mixed(); int only() override; };
class Listener { public: virtual ~Listener() = default; virtual void on(int event, const char* what) = 0; };
void fire(Listener& l, int n);
Shape* make(double side);
void destroy(Shape* s);
double total(const Shape* const* list, int n);
Named* cross(Shape* s);
Square& strict(Shape& s);
void* whole(Named* n);
int late(Inline* p);
Inline* make_late();
long describe(Named& n);
int only(Bare* b);
}
