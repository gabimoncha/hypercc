#pragma once
// new[] in one file and delete[] in another, for every kind of cookie.
#include <cstddef>
void note(int value);  // Called by each destructor that runs code.
struct Plain { int v; };
struct Owned { int v; ~Owned(); };
struct Quiet { int v; ~Quiet() = default; };
struct Late { int v; ~Late(); };  // Defaulted outside the class.
struct Holds { char c; Owned o; };
struct Nests { Quiet q; short s; };
struct Table { int v; virtual ~Table(); virtual int get() const; };
struct alignas(16) Half { int v; ~Half(); };
struct alignas(32) Wide { int v; ~Wide(); };
struct alignas(64) Still { int v; ~Still() = default; };
#define ARRAY_KINDS(X) X(Plain) X(Owned) X(Quiet) X(Late) X(Holds) X(Nests) X(Table) X(Half) X(Wide) X(Still)
#define DECLARE(T) T* make(T*, std::size_t n); void drop(T* p);
ARRAY_KINDS(DECLARE)
using Row = Owned[3];
Row* make(Row*, std::size_t n);
void drop(Row* p);
// The same class after the compiler has seen its destructor defaulted.
Late* late_again(std::size_t n);
#ifndef DEFAULT_ARRAY_OPERATORS
// The class asks for the size, so a trivial element gets a cookie as well.
struct Sized {
    int v;
    static void* operator new[](std::size_t n);
    static void operator delete[](void* p, std::size_t n);
};
Sized* make(Sized*, std::size_t n);
void drop(Sized* p);
// A placement form that is not the reserved one also leaves a cookie.
struct Pool { void* block; std::size_t size; };
void* operator new[](std::size_t n, Pool& pool);
Owned* place(Pool& pool, std::size_t n);
#endif
