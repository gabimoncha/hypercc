#pragma once
#include <array>
#include <span>
#ifdef __ANDROID__
#include <string_view>
#endif

namespace bridge {
struct Meter {
    int value;
    explicit Meter(int);
    ~Meter();
    int add(int);
    int get() const;
    int operator()(int) const;
    static int twice(int);
};
struct Host {
    int value;
    explicit Host(int);
    ~Host();
    int add(int) const;
};
struct Source {
    virtual int read(int) const = 0;
    virtual ~Source() = default;
    virtual int scale(int) const = 0;
};
using Callback = int (*)(int);
int peer(int);
int local(int);
int call_host(int);
int invoke(Callback, int);
Callback pick(int);
int combine(const Meter&, const Meter&);
int combine(int, int);
int dispatch(const Source&, int);
long widen(signed char, unsigned short, int);
double mixed(double, float, int);
int endpoints(const std::array<int, 4>&);
int endpoints(const std::span<const int>&);
#ifdef __ANDROID__
int letters(const std::string_view&);
#endif
}
