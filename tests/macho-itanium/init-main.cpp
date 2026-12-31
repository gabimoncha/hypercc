#include "init.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>
void finish(const char* n) { std::printf("-%s", n); }
static std::atomic<int> building{0}, entering{0}, built{0};
void construct() {
    // Hold the guard until the other thread has asked for the object, then
    // give it time to return early if it mistakes the pending guard for done.
    building = 1;
    while (!entering) {}
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    built = 1;
}
int main() {
    Trace *a, *b;
    int seen = -1;
    std::thread t([&] { a = &lazy(0); });
    std::thread u([&] {
        while (!building) {}
        entering = 1;
        b = &lazy(0);
        seen = built;
    });
    t.join(), u.join();
    std::printf("%s %d %d %d %d%d%d ", journal.c_str(), computed, look("b"), look("c"), a == b, &lazy(1) == a, seen);
    return seen != 1;
}
