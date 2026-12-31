#include "itanium-std.hpp"
#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <functional>
#include <map>
#include <mutex>
#include <string>

namespace layout {
static const size_t table[] = {LAYOUTS};
int count() { return sizeof table / sizeof *table; }
size_t at(int i) { return table[i]; }
int bits(Bits& b) {
    int r = b.a * 1000 + b.b + int(b.d >> 30) + int(b.e);
    b.b = -9, b.e = 77;
    return r;
}
int bits2(Bits2& b) { return b.a * 100 + b.b * 10 + b.z; }
long fields(Std& s) {
    long r = s.p.first + s.p.second + s.v.back() + *s.u + s.a + s.r[2] + s.s[1] + s.tail;
    s.v.push_back(8);
    s.u.reset(new int(55));
    s.a += 3;
    return r;
}
}

namespace lib {
Batch::Batch(int first, int count) : item_(new Item(first)) {
    for (int i = 0; i < count; ++i) values_.push_back(first + i);
}
Batch::~Batch() {}
void Batch::append(const std::vector<int>& more) { values_.insert(values_.end(), more.begin(), more.end()); }
std::vector<int>& Batch::values() { return values_; }
long Batch::weigh(int a, long b, unsigned c, int d, long e, int f, unsigned g, long h, int i) const {
    return item_->n + a + 2 * b + 3 * c + 4 * d + 5 * e + 6 * f + 7l * g + 8 * h + 9 * i;
}
Batch::operator std::vector<int>&() { return values_; }

Node::~Node() { count(-1); }
Leaf::Leaf(std::vector<int>&& v) : values(static_cast<std::vector<int>&&>(v)) { count(1); }
Leaf::~Leaf() {}
int Leaf::weigh() const { return sum(values); }
const std::vector<int>* Leaf::data() const { return &values; }
void Forest::add(std::unique_ptr<Node>&& n) { nodes.push_back(static_cast<std::unique_ptr<Node>&&>(n)); }
int Forest::weigh() const {
    int r = 0;
    for (const std::unique_ptr<Node>& n : nodes) r += n->weigh() + (n->data() ? int(n->data()->size()) * 1000 : 0);
    return r;
}
int Forest::prune(int least) {
    return int(std::erase_if(nodes, [least](const std::unique_ptr<Node>& n) { return n->weigh() < least; }));
}

int sum(const std::vector<int>& v) {
    int r = 0;
    for (int x : v) r += x;
    return r;
}
void grow(std::vector<int>& v, int count) {
    for (int i = 0; i < count; ++i) v.push_back(int(v.size()));
}
void fill(std::vector<std::vector<int>>& v, int n) {
    v.resize(n);
    for (int i = 0; i < n; ++i) v[i].assign(i, i);
}
void edit(Items& v) {
    v.erase(v.begin());
    v.insert(v.begin() + 1, Item(40));
    for (int i = 0; i < 20; ++i) v.emplace_back(i);
    std::stable_sort(v.begin(), v.end(), [](const Item& a, const Item& b) { return a.n > b.n; });
    Items copy = v;
    v.swap(copy);
}
void drain(std::vector<int>& v, Sink& s) {
    std::vector<int> part;
    for (int x : v) {
        part.push_back(x);
        if (part.size() == 3) s.take(part, x), part.clear();
    }
    v = std::vector<int>{s.total()};
}
int fold(const std::vector<int>& v, Fold f) {
    int r = 0;
    for (int x : v) r = f(r, x);
    return r;
}
static int minus(int a, int b) { return a - b; }
// The wrapper holds a host address, a private function and a closure in turn.
int stored(int n, Fold host) {
    std::function<int(int, int)> f = host;
    int r = f(n, 3);
    f = minus;
    r = r * 100 + f(n, 3);
    f = [n](int a, int b) { return a * b + n; };
    return r * 100 + f(n, 3);
}
long relay(Many f, unsigned n) { return f(1, 2, 3, 4, 5, 6, 7, 8, n); }
int own(std::unique_ptr<Item>& p, int n) {
    int r = p->n;
    p = std::make_unique<Item>(n);
    return r;
}
Item* make(int n) { return new Item(n); }
void drop(Item* p) { delete p; }
int shared(int n) {
    std::shared_ptr<Item> a = std::make_shared<Item>(n), b = a;
    std::shared_ptr<Item> c(new Item(n), [](Item* p) { delete p; });
    std::weak_ptr<Item> w = a;
    a.reset();
    return b->n + c->n + int(w.use_count());
}
std::vector<layout::Over>* aligned(int n) {
    auto* v = new std::vector<layout::Over>(n);
    v->push_back({'z'});
    return v;
}
void release(std::vector<layout::Over>* v) { delete v; }
int text(int n) {
    std::map<int, std::string> m;
    for (int i = 0; i < n; ++i) m[i * 7 % n] = std::string(i, 'x') + std::to_string(i);
    int r = 0;
    for (auto& [k, s] : m) r += int(s.size());
    return r;
}
int first(const std::initializer_list<int>& l) { return l.size() == 3 ? *l.begin() : -1; }
int set_errno(int n) {
    int old = errno;
    errno = n;
    return old;
}
const char* environment(const char* name) { return std::getenv(name); }
void at_exit(void (*f)()) { std::atexit(f); }
static std::mutex lock;
static std::atomic<long> atomics;
static long plain;
void bump(int n) {
    for (int i = 0; i < n; ++i) {
        std::lock_guard<std::mutex> hold(lock);
        ++plain;
        atomics.fetch_add(1);
    }
}
long bumped() { return plain == atomics ? plain : -1; }
}
