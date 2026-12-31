#!/usr/bin/env bash
# The bundled runtime shares a void(void*) dispatcher with pthread TLS cleanup.
set -euo pipefail
cc=${1:?pass the compiler executable}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cat > "$tmp/dispatch.cpp" <<'CPP'
#include <thread>
#include <unordered_map>
void destroy();
struct Value { ~Value() { destroy(); } };
void unused(std::unordered_map<int, Value>& map) { map.emplace(1, Value{}); }
int main() {
    int value = 0;
    try { throw 7; } catch (int i) { value = i; }
    std::thread worker([&] { value += 35; });
    worker.join();
#ifdef USE_MAP
    std::unordered_map<int, Value> m;
    unused(m);
#endif
    return value != 42;
}
CPP

# Inject one failed allocation at the first growth and again at reserve.
# This bounded arena is used only by the single-threaded test executable.
cat > "$tmp/buckets.cpp" <<'CPP'
#include <cstdlib>
#include <unordered_map>
#include <unordered_set>

alignas(16) static unsigned char pool[1024 * 1024];
static size_t used;
static size_t fail_size;
static int blocked;
static int alive;

extern "C" void* malloc(size_t n) noexcept {
    if (fail_size && n == fail_size) {
        ++blocked;
        fail_size = 0;
        return nullptr;
    }
    if (n > sizeof(pool) - used) return nullptr;
    auto* p = pool + used;
    used += (n + 15) & ~size_t(15);
    return p;
}
extern "C" void free(void*) noexcept {}

struct Value {
    int id;
    Value(int v) : id(v) { ++alive; }
    Value(const Value& v) : id(v.id) { ++alive; }
    ~Value() { --alive; }
};

int main() {
    {
        std::unordered_map<int, Value> m;
        for (int i = 0; i != 4; ++i) m.emplace(i, i);
        if (alive != 4) return 1;
        fail_size = 16 * sizeof(void*);
        try {
            m.emplace(4, 4);
            return 2;
        } catch (const std::bad_alloc&) {}
        if (blocked != 1 || alive != 4 || m.size() != 4 || m.count(4)) return 3;
        fail_size = 64 * sizeof(void*);
        try {
            m.reserve(64);
            return 4;
        } catch (const std::bad_alloc&) {}
        if (blocked != 2 || alive != 4 || m.size() != 4) return 5;
        for (int i = 4; i < 128; ++i) m.emplace(i, i);
        m.reserve(512);
        for (int i = 0; i < 128; ++i)
            if (m.at(i).id != i) return 6;
        if (alive != 128) return 7;
    }
    std::unordered_set<int> s;
    for (int i = 0; i != 64; ++i) s.emplace(i);
    return (alive || s.size() != 64 || !s.contains(63)) ? 8 : 0;
}
CPP

for level in 0 3; do
    build=("$cc" -std=c++23 -j3 --cache=off "-O$level")
    for test in dispatch buckets; do
        "${build[@]}" "$tmp/$test.cpp" -o "$tmp/app"
        "$tmp/app"
    done
    if "${build[@]}" -DUSE_MAP "$tmp/dispatch.cpp" -o "$tmp/live" > "$tmp/log" 2>&1; then
        echo "accepted a reachable missing destructor dependency" >&2
        exit 1
    fi
    grep -Fq "'destroy()' is declared but never defined" "$tmp/log"
done
echo 'Unordered cleanup checks passed'
