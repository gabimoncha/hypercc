#pragma once
#include <string>
struct Sum { double operator()(int n) const; };
struct Big { long v[3]; };
double add(int n, ...);
int add2(int n, ...);
// Fixed arguments overflow to the stack before the variadic ones.
Big pick(Big b, int a, int c, int d, int e, int f, int g, int h, int i, ...);
Big many(int a);
std::string show(double x, const char* s);
int none();
