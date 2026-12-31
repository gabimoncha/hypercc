// MIT License, see LICENSE
#include <atomic>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct Guard {
    int* count;
    ~Guard() { ++*count; }
};
std::atomic<int> completed{0};
void raise_error(int value, int* count) {
    Guard cleanup{count};
    throw value;
}
int increment(int n) { return n + 1; }
int decrement(int n) { return n - 1; }
struct Shared {
    std::mutex lock;
    int counter = 0;
    std::shared_ptr<int> owner = std::make_shared<int>(42);
};
Shared* state;
struct alignas(64) Wide { double d[8]; };
}

// Host threads enter without going through the standalone thread launcher.
extern "C" void prepare() noexcept {
    state = new Shared;
}

extern "C" int churn(int n) noexcept {
    for (int i = 0; i < n; ++i) {
        std::lock_guard<std::mutex> guard(state->lock);
        ++state->counter;
    }
    for (int i = 0; i < n; ++i) {
        auto copy = state->owner;
        if (*copy != 42) return 1;
    }
    return 0;
}

extern "C" void collect(int* counter, long* owners) noexcept {
    *counter = state->counter;
    *owners = state->owner.use_count();
    delete state;
    state = nullptr;
}

extern "C" int aligned(int n) noexcept {
    std::vector<Wide> v(n);
    return reinterpret_cast<unsigned long>(v.data()) % alignof(Wide);
}

extern "C" int aliases() noexcept {
    std::vector<int> v(16, 7);
    while (v.size() < v.capacity()) v.push_back(7);
    v.front() = 42;
    v.push_back(v.front());
    if (v.back() != 42) return 1;
    std::string s(128, 'x');
    s[0] = 'a';
    s[127] = 'b';
    s.append(s);
    s.insert(0, s);
    s.replace(0, 128, s);
    if (s.size() != 896) return 2;
    for (int i = 0; i < 896; ++i)
        if (s[i] != (i % 128 == 0 ? 'a' : i % 128 == 127 ? 'b' : 'x')) return 3;
    return 0;
}

extern "C" int exercise(int value) noexcept {
    int count = 0;
    try {
        raise_error(value, &count);
    } catch (int caught) {
        if (caught != value || count != 1) return -1;
        try {
            throw std::logic_error("nested");
        } catch (const std::logic_error& e) {
            if (e.what()[0] != 'n') return -2;
        }
        ++completed;
        auto transform = value & 1 ? increment : decrement;
        return transform(caught);
    }
    return -3;
}

extern "C" int finish(int expected) noexcept {
    return completed.compare_exchange_strong(expected, 0) ? 0 : -1;
}

extern "C" int escape(int value) noexcept {
    int count = 0;
    raise_error(value, &count);
    return 99;
}
