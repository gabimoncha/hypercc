// Built by the platform compiler. Checks where each array starts inside its
// block, what the cookie holds, and that the block is what gets freed.
#include "itanium-array.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#ifdef __APPLE__
#include <malloc/malloc.h>
#else
#include <new>
struct Block { void* p; std::size_t n; };
static Block blocks[64];
static void* take(std::size_t n, std::size_t align) {
    void* p = nullptr;
    if (posix_memalign(&p, align < 16 ? 16 : align, n ? n : 1)) std::abort();
    for (Block& b : blocks) if (!b.p) return b = {p, n}, p;
    std::abort();
}
static void give(void* p) {
    if (!p) return;
    for (Block& b : blocks) if (b.p == p) return b.p = nullptr, std::free(p);
    std::fprintf(stderr, "freed an address inside a block\n");
    std::abort();
}
void* operator new(std::size_t n) { return take(n, 16); }
void* operator new[](std::size_t n) { return take(n, 16); }
void* operator new(std::size_t n, std::align_val_t a) { return take(n, std::size_t(a)); }
void* operator new[](std::size_t n, std::align_val_t a) { return take(n, std::size_t(a)); }
void operator delete(void* p) noexcept { give(p); }
void operator delete[](void* p) noexcept { give(p); }
void operator delete(void* p, std::size_t) noexcept { give(p); }
void operator delete[](void* p, std::size_t) noexcept { give(p); }
void operator delete(void* p, std::align_val_t) noexcept { give(p); }
void operator delete[](void* p, std::align_val_t) noexcept { give(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { give(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { give(p); }
#endif
static int noted, order;
void note(int value) { ++noted, order = order * 7 + value; }
static std::size_t sized;
void* Sized::operator new[](std::size_t n) { return sized = n, std::malloc(n); }
void Sized::operator delete[](void* p, std::size_t n) { if (n != sized) std::abort(); std::free(p); }

void* operator new[](std::size_t n, Pool& pool) { return pool.size = n, pool.block; }

static std::size_t word(const void* p) { std::size_t n; std::memcpy(&n, p, sizeof n); return n; }
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "%s[%zu]: %s\n", name, n, #x); return false; } } while (0)
static int& value(Plain& x) { return x.v; }
template <class T> static int& value(T& x) { return x.v; }
static int& value(Holds& x) { return x.o.v; }
static int& value(Nests& x) { return x.q.v; }

// `per` counts the class objects in one element of a nested array.
template <class T, class E = T>
static bool check(const char* name, std::size_t n, bool cookie, bool runs, bool own = false, std::size_t per = 1) {
    T* p = make((T*)nullptr, n);
    E* e = reinterpret_cast<E*>(p);
    std::size_t count = n * per;
#ifdef __APPLE__
    std::size_t head = !cookie ? 0 : alignof(E) > 16 ? alignof(E) : 16;
#else
    std::size_t head = !cookie ? 0 : alignof(E) > 8 ? alignof(E) : 8;
#endif
    char* base = reinterpret_cast<char*>(p) - head;
    CHECK(reinterpret_cast<std::uintptr_t>(p) % alignof(E) == 0);
#ifdef __APPLE__
    CHECK(malloc_size(base) >= head + count * sizeof(E));
    if (cookie) CHECK(word(base) == sizeof(E) && word(base + 8) == count);
#else
    if (!own) {
        std::size_t size = ~std::size_t{};
        for (const Block& b : blocks) if (b.p == base) size = b.n;
        CHECK(size == head + count * sizeof(E));
    }
    if (cookie) CHECK(word(base + head - 8) == count);
#endif
    if (own) CHECK(sized == head + count * sizeof(E));
    int want = 0;
    for (std::size_t i = 0; i < count; ++i) value(e[i]) = int(i + 1);
    for (std::size_t i = count; i-- > 0;) want = want * 7 + int(i + 1);
    noted = order = 0;
    drop(p);
    CHECK(noted == (runs ? int(count) : 0) && order == (runs ? want : 0));
#ifndef __APPLE__
    for (const Block& b : blocks) CHECK(b.p == nullptr);
#endif
    return true;
}
static bool others() {
    const char* name = "others";
    std::size_t n = 3;
    alignas(16) char space[64];
    Pool pool{space, 0};
    Owned* placed = place(pool, n);
#ifdef __APPLE__
    std::size_t head = 16;
    CHECK(word(space) == sizeof(Owned) && word(space + 8) == n);
#else
    std::size_t head = 8;
    CHECK(word(space) == n);
#endif
    CHECK(reinterpret_cast<char*>(placed) == space + head && pool.size == head + n * sizeof(Owned));
    Late* late = late_again(n);
    CHECK(word(reinterpret_cast<char*>(late) - 8) == n);
    drop(late);
    return true;
}
int main() {
    bool ok = others();
    for (std::size_t n : {std::size_t{0}, std::size_t{1}, std::size_t{5}}) {
        ok &= check<Plain>("Plain", n, false, false);
        ok &= check<Owned>("Owned", n, true, true);
        ok &= check<Quiet>("Quiet", n, false, false);
        ok &= check<Late>("Late", n, true, false);
        ok &= check<Holds>("Holds", n, true, true);
        ok &= check<Nests>("Nests", n, false, false);
        ok &= check<Table>("Table", n, true, true);
        ok &= check<Half>("Half", n, true, true);
        ok &= check<Wide>("Wide", n, true, true);
        ok &= check<Still>("Still", n, false, false);
        ok &= check<Row, Owned>("Row", n, true, true, false, 3);
        ok &= check<Sized>("Sized", n, true, false, true);
    }
    return !ok;
}
