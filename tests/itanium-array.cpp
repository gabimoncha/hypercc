#define DEFAULT_ARRAY_OPERATORS
#include "itanium-array.hpp"
#ifndef DROPS
#define MAKE(T) T* make(T*, std::size_t n) { return new T[n]; }
ARRAY_KINDS(MAKE)
Row* make(Row*, std::size_t n) { return new Row[n]; }
Owned::~Owned() { note(v); }
Late::~Late() = default;
Late* late_again(std::size_t n) { return new Late[n]; }
Table::~Table() { note(v); }
int Table::get() const { return v; }
Half::~Half() { note(v); }
Wide::~Wide() { note(v); }
#else
#define DROP(T) void drop(T* p) { delete[] p; }
ARRAY_KINDS(DROP)
void drop(Row* p) { delete[] p; }
#endif
