#include "itanium.hpp"

namespace bridge {
static int destroyed;
Host::Host(int i) : value(i * 5) {}
Host::~Host() { ++destroyed; }
int Host::add(int n) const { return value + n; }
int peer(int n) {
    if (n == -1) ++destroyed;
    return n + 7;
}
struct Provider final : Source {
    int bias = 7;
    int read(int n) const override { return n + bias; }
    int scale(int n) const override { return n * bias; }
};
}

int main() {
    using namespace bridge;
    {
        Meter a(5), b(7);
        if (a.add(3) != 8 || a.get() != 8 || a(3) != 24 || Meter::twice(9) != 18) return 1;
        if (combine(a, b) != 15 || combine(9, 3) != 6) return 2;
        if (call_host(2) != 19 || destroyed != 1) return 3;
    }
    if (destroyed != 3) return 4;
    if (pick(0) != &local || pick(1) != &peer || pick(0)(3) != 14 || invoke(peer, 1) != 8) return 5;
    Provider p;
    if (dispatch(p, 4) != -17) return 6;
    if (widen(-7, 65000, -70000) != -5007 || mixed(1.25, 4.0f, -2) != 3.0) return 7;
    std::array<int, 4> a{9, 3, 7, -4};
    std::span<const int> s(a.data() + 1, 2);
    if (endpoints(a) != 5 || endpoints(s) != 10) return 8;
#ifdef __ANDROID__
    if (letters("demo") != 104) return 9;
#endif
}
