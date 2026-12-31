// Built three times: a native object that defines main, a second native
// object, and the peer. No object sees the whole program.
#include <mutex>

struct Item {
    int n = 3;
    Item() = default; // inline, so every object has a copy
    ~Item();
};
int scaled(int, int);
int second();
int foreign();
void bump(int);
long bumped();

#if defined(PEER)
#include <thread>
Item::~Item() {}
int foreign() {
    std::thread a(bump, 200000), b(bump, 200000), c(bump, 200000);
    a.join(), b.join(), c.join();
    return scaled(1, 5) == 301 && bumped() == 600000 ? 0 : 1;
}
#elif defined(SECOND)
int second() { Item i; return i.n; }
#else
[[gnu::noinline]] int scaled(int a, int times) {
    for (int i = 0; i < times; ++i) a = a * 3 + i;
    return a;
}
static std::mutex lock;
static long count;
void bump(int n) {
    for (int i = 0; i < n; ++i) {
        std::lock_guard guard(lock);
        count = count + 1;
    }
}
long bumped() { return count; }
int main() {
    Item i;
    if (scaled(1, 2) != 10 || scaled(5, 2) != 46 || i.n + second() != 6) return 2;
    return foreign();
}
#endif
