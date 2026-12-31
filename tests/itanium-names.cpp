// Compare every external name here with the platform compiler's.
#include <cstddef>
#include <cstdint>
#include <vector>

namespace a {
namespace b {
struct S {
    struct I { int q; };
    enum E { e0 };
    enum class F : short { f0 };
    int x;
    S(int);
    S(const S&);
    ~S();
    S& operator=(const S&);
    operator int() const;
    operator I*();
    explicit operator const S*() const;
    int operator[](int) const;
    I* in(I*);
    static void st(S*, S*, const S*);
    int en(E, F);
    int m() volatile;
    int l() &;
    int r() &&;
    bool operator==(const S&) const;
    S* operator->();
    S& operator++();
    S& operator++(int);
    void* operator new(size_t);
    void operator delete(void*);
};
S::S(int n) : x(n) {}
S::S(const S& o) : x(o.x) {}
S::~S() {}
S& S::operator=(const S& o) { x = o.x; return *this; }
S::operator int() const { return x; }
S::operator I*() { return nullptr; }
S::operator const S*() const { return this; }
int S::operator[](int i) const { return x + i; }
S::I* S::in(I* i) { return i; }
void S::st(S*, S*, const S*) {}
int S::en(E, F) { return 1; }
int S::m() volatile { return x; }
int S::l() & { return x; }
int S::r() && { return x; }
bool S::operator==(const S& o) const { return x == o.x; }
S* S::operator->() { return this; }
S& S::operator++() { return *this; }
S& S::operator++(int) { return *this; }
static char storage[64];
void* S::operator new(size_t) { return storage; }
void S::operator delete(void*) {}
int f(S&, S::I&, S::E, const S::F*) { return 1; }
int operator+(const S& a, const S& b) { return a.x + b.x; }
int operator-(const S& a) { return -a.x; }
int operator""_u(unsigned long long n) { return int(n); }
template <class T, int N> struct T1 { T a[N]; };
int tt(T1<int, 4>&, T1<S, 2>*, T1<int, -1 + 3>&) { return 0; }
int fn(int (*)(int, S*), void (*)(), S* (**)(S&)) { return 0; }
int arr(int (&)[4], const char* (&)[2], int (*)[3]) { return 0; }
}
using b::S;
int g(S*) { return 1; }
}
// The conversion's own type is qualified.
struct Convert { operator a::b::S*() const; };
Convert::operator a::b::S*() const { return nullptr; }
namespace a1 {
inline namespace v2 {
struct P { int z; };
int pf(P*) { return 1; }
}
int pg(P*, P*) { return 1; }
}
int ty(char, signed char, unsigned char, short, unsigned short) { return 0; }
int ty2(int, unsigned, long, unsigned long, long long) { return 0; }
int ty3(unsigned long long, bool, wchar_t, char16_t, char32_t) { return 0; }
int ty4(char8_t, float, double, std::nullptr_t, void*) { return 0; }
int cv(const char*, char* const, const volatile int*, int&&, const int&) { return 0; }
int sized(int64_t, uint32_t, size_t, ptrdiff_t, intptr_t) { return 0; }
int wide(__int128*, unsigned __int128*) { return 0; }
int nest(int* const*, int** const*, const int* const*) { return 0; }
int nx(void (*)() noexcept, void (&)(int)) { return 0; }
// Records and interfaces that mention themselves.
struct Node { Node* next; void (*visit)(Node&); };
struct Visitor { virtual void visit(Visitor&, Node*) = 0; };
int walk(Node& n) { n.visit(n); return 0; }
int each(Visitor& v, std::vector<Visitor*>& all) {
    for (Visitor* p : all) p->visit(v, nullptr);
    return int(all.size());
}
enum Un : unsigned { u0 };
enum class Sc { s0 };
int en(Un, Sc, Un*) { return 0; }
union U { int a; float b; };
int un(U&, const U*) { return 0; }
extern "C" int plain(int a) { return a; }
extern "C" { namespace q { int inner(int a) { return a; } } }
namespace {
struct Z { int q; };
int hidden(Z* z) { return z->q; }
}
static int local(int a) { return a; }
int uses(int a) { Z z{a}; return hidden(&z) + local(a); }
void* operator new[](size_t, int* p) { return p; }
