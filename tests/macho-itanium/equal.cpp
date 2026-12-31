// A defaulted comparison finds the library's operators next to a global one.
#include "equal.h"
bool operator==(const Other& a, const Other& b) { return a.f == b.f; }
bool same(const Item& a, const Item& b) { return a == b; }
bool differ(const List& a, const List& b) { return a != b; }
// Member functions as template arguments: plain, const, virtual and inherited.
template <auto Get, auto Set, class T> static bool update(Style& s, T v) {
    if ((s.*Get)() == v) return false;
    (s.*Set)(v);
    return true;
}
bool set_width(Style& s, float w) { return update<&Style::width, &Style::set_width>(s, w); }
bool set_label(Style& s, std::string l) { return update<&Style::label, &Style::set_label>(s, l); }
int depth(Style* s) { return (s->*(&Base::depth))(); }
