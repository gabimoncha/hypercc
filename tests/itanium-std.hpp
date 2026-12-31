#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace layout {
struct E {};
struct E2 {};
struct A { int a; char b; };
struct B : A { char c; };
struct NP { NP(); int a; char b; private: char z; };
struct D1 : NP { char c; };
struct D2 : E { int x; };
struct D3 : E, E2 { char q; };
struct D4 : E { E e; int y; };
struct Bits { unsigned a : 3; int b : 20; char c; unsigned long d : 40; unsigned long e : 30; };
struct Bits2 { int a : 5; int : 0; char b : 3; bool z : 1; };
struct alignas(32) Over { char a; };
struct Outer { char x; Over a; char y; };
#pragma pack(push, 1)
struct Packed { char a; int b; double c; };
#pragma pack(pop)
struct Unique { [[no_unique_address]] E e; int a; };
struct Anon { int a; union { int b; double c; }; struct { char d; int e; }; };
struct Mixed { char a; short b; wchar_t w; char16_t u; float f; bool g; void* p; __int128 i; };
struct Std {
    std::pair<char, long> p;
    std::vector<int> v;
    std::unique_ptr<int> u;
    std::atomic<short> a;
    std::array<char, 3> r;
    std::span<int> s;
    char tail;
};
#define SIZE(T) sizeof(T), alignof(T)
#define LAYOUTS \
    SIZE(A), SIZE(B), offsetof(B, c), SIZE(NP), SIZE(D1), offsetof(D1, c), SIZE(D2), offsetof(D2, x), SIZE(D3), \
    offsetof(D3, q), SIZE(D4), offsetof(D4, y), SIZE(Bits), offsetof(Bits, c), SIZE(Bits2), SIZE(Over), SIZE(Outer), \
    offsetof(Outer, y), SIZE(Packed), offsetof(Packed, c), SIZE(Unique), offsetof(Unique, a), SIZE(Anon), \
    offsetof(Anon, c), offsetof(Anon, e), SIZE(Mixed), offsetof(Mixed, b), offsetof(Mixed, w), offsetof(Mixed, u), \
    offsetof(Mixed, g), offsetof(Mixed, i), SIZE(Std), offsetof(Std, v), offsetof(Std, u), offsetof(Std, a), \
    offsetof(Std, r), offsetof(Std, s), offsetof(Std, tail), SIZE(std::initializer_list<int>), \
    size_t(char(-1) < 0), size_t(wchar_t(-1) < 0)
int count();
size_t at(int);
int bits(Bits&);
int bits2(Bits2&);
long fields(Std&);
}

namespace lib {
void count(int change); // Tracks live items in the host.
struct Item {
    int n;
    explicit Item(int i) : n(i) { count(1); }
    Item(const Item& o) : n(o.n) { count(1); }
    Item& operator=(const Item& o) = default;
    ~Item() { count(-1); }
};
using Items = std::vector<Item>;
struct Sink {
    virtual void take(const std::vector<int>&, int) = 0;
    virtual int total() const = 0;
};
class Batch {
public:
    Batch(int first, int count);
    ~Batch();
    Batch(const Batch&) = delete;
    void append(const std::vector<int>& more);
    std::vector<int>& values();
    long weigh(int a, long b, unsigned c, int d, long e, int f, unsigned g, long h, int i) const;
    operator std::vector<int>&();
private:
    std::vector<int> values_;
    std::unique_ptr<Item> item_;
};
// Polymorphic owners. hypercc emits the vtables of Node and Leaf, and each
// side stores its own objects in the other side's containers.
struct Node {
    virtual ~Node();
    virtual int weigh() const = 0;
    virtual const std::vector<int>* data() const { return nullptr; }
};
struct Leaf : Node {
    std::vector<int> values;
    explicit Leaf(std::vector<int>&& v);
    ~Leaf() override;
    int weigh() const override;
    const std::vector<int>* data() const override;
};
struct Forest {
    std::vector<std::unique_ptr<Node>> nodes;
    void add(std::unique_ptr<Node>&& n);
    int weigh() const;
    int prune(int least);
};
using Fold = int (*)(int, int);
using Many = long (*)(long, long, long, long, long, long, long, long, unsigned);

int sum(const std::vector<int>&);
void grow(std::vector<int>&, int count);
void fill(std::vector<std::vector<int>>&, int n);
void edit(Items&);
void drain(std::vector<int>&, Sink&);
int fold(const std::vector<int>&, Fold);
int stored(int n, Fold host);
long relay(Many, unsigned);
int own(std::unique_ptr<Item>&, int);
Item* make(int);
void drop(Item*);
int shared(int);
std::vector<layout::Over>* aligned(int);
void release(std::vector<layout::Over>*);
int text(int);
int first(const std::initializer_list<int>&);
int set_errno(int);
const char* environment(const char*);
void at_exit(void (*)());
void bump(int);
long bumped();
}
