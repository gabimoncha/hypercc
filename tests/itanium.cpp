#include "itanium.hpp"

namespace bridge {
Meter::Meter(int n) : value(n) {}
Meter::~Meter() { peer(-1); }
int Meter::add(int n) { return value += n; }
int Meter::get() const { return value; }
int Meter::operator()(int n) const { return value * n; }
int Meter::twice(int n) { return n * 2; }

static int offset(int n) { return n + 4; }
int local(int n) { return offset(n) * 2; }
int call_host(int n) {
    Host host(n);
    return host.add(peer(n));
}
int invoke(Callback cb, int n) { return cb(n); }
static Callback table[] = {local, peer};
Callback pick(int n) { return table[n]; }
int combine(const Meter& a, const Meter& b) { return a.get() + b.get(); }
int combine(int a, int b) { return a - b; }
int dispatch(const Source& s, int n) { return s.read(n) - s.scale(n); }
long widen(signed char a, unsigned short b, int c) { return long(a) + b + c; }
double mixed(double x, float y, int n) { return x * y + n; }
int endpoints(const std::array<int, 4>& a) { return a[0] + a[3]; }
int endpoints(const std::span<const int>& s) { return s[0] + s[s.size() - 1]; }
#ifdef __ANDROID__
int letters(const std::string_view& s) { return int(s[0]) + int(s.size()); }
#endif
}
