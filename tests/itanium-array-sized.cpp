// Apart from the over-aligned classes, which cannot be combined with a
// class-specific operator in one file on ELF.
#include "itanium-array.hpp"
#ifndef DROPS
Sized* make(Sized*, std::size_t n) { return new Sized[n]; }
Owned* place(Pool& pool, std::size_t n) { return new (pool) Owned[n]; }
#else
void drop(Sized* p) { delete[] p; }
#endif
