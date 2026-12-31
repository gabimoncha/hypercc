#include "equal.h"
Base::~Base() {}
int Base::depth() const { return 1; }
float Style::width() const { return width_; }
void Style::set_width(float w) { width_ = w; }
int Style::depth() const { return 2; }
struct Deeper : Style { int depth() const override { return 3; } };
int main() {
    Deeper s;
    if (!set_width(s, 2) || set_width(s, 2) || s.width_ != 2 || !set_label(s, "x") || set_label(s, "x") || s.label_ != "x") return 2;
    if (depth(&s) != 3) return 3;
    Item a{"a string that does not fit inline", 1}, b = a, c = a;
    c.name.back() = 'X';
    List x{{a, c}, std::make_shared<int>(1), {2}}, y = x, z = x;
    z.items[1] = a;
    return !same(a, b) || same(a, c) || differ(x, y) || !differ(x, z);
}
