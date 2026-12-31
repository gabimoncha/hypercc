#!/bin/bash
set -euo pipefail
cc=${1:?usage: bash tests/macho-exceptions.sh /path/to/hypercc}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export FTLC_VERIFY_IR=1 FTLC_NOCACHE=1
flags=(--macho-cxx --macho-closed --macho-exceptions)
cat > "$tmp/module.cpp" <<'EOF'
#ifndef __cpp_exceptions
#error missing private exceptions
#endif
#include <atomic>
#include <exception>
#include <memory>
#include <mutex>
#define EXPORT(name) extern "C" __attribute__((export_name(#name)))
static std::atomic<int> arrived{0};
static std::atomic<int> entering{0};
static int total;
static std::atomic<int> attempts{0};
static int initialize() {
    int old = attempts.load();
    while (!attempts.compare_exchange_weak(old, old + 1)) {}
    // Keep the guard busy until all callers have reached the same static.
    while (entering.load() != 4) {}
    if (old < 2) throw 17;
    return 23;
}
EXPORT(retry) int retry() noexcept {
    int old = entering.load();
    while (!entering.compare_exchange_weak(old, old + 1)) {}
    for (;;) {
        try {
            static int value = initialize();
            return value;
        } catch (int n) {
            if (n != 17) return -1;
        }
    }
}
EXPORT(tries) int tries() noexcept { return attempts.load(); }
struct Guard {
    int* count;
    ~Guard() { *count += std::uncaught_exceptions(); }
};
static void raise_value(int n, int* count) {
    Guard guard{count};
    throw std::make_shared<int>(n);
}
EXPORT(isolated) int isolated(int n, int synchronize) noexcept {
    static std::mutex lock;
    int destroyed = 0;
    try {
        try {
            raise_value(n, &destroyed);
        } catch (const std::shared_ptr<int>& p) {
            if (synchronize) {
                int old = arrived.load();
                while (!arrived.compare_exchange_weak(old, old + 1)) {}
                // All four threads must have a live, distinct handled exception.
                while (arrived.load() != 4) {}
            }
            try { throw -n; } catch (int inner) { if (inner != -n) return -1; }
            if (*p != n) return -2;
            throw;
        }
    } catch (const std::shared_ptr<int>& p) {
        if (destroyed != 1 || std::uncaught_exceptions()) return -3;
        std::lock_guard<std::mutex> hold(lock);
        ++total;
        return *p;
    }
    return -4;
}
EXPORT(count) int count() noexcept { return total; }
static void escape() { throw 42; }
EXPORT(uncaught) void uncaught() noexcept { escape(); }
EOF

cat > "$tmp/host.cpp" <<'EOF'
#include <csignal>
#include <cstdlib>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
extern "C" int isolated(int, int), retry(), count(), tries();
extern "C" void uncaught();
int main() {
    alarm(30);
    pid_t pid = fork();
    if (pid < 0) return 2;
    if (!pid) {
        signal(SIGABRT, [](int) { _exit(42); });
        try { uncaught(); } catch (...) { _exit(3); }
        _exit(4);
    }
    int status;
    if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status) != 42) return 5;
    std::thread workers[4];
    for (int i = 0; i < 4; ++i) workers[i] = std::thread([i] {
        if (retry() != 23) std::abort();
        for (int j = 0; j < 1000; ++j) {
            int n = i * 1000 + j + 1;
            if (isolated(n, j == 0) != n) std::abort();
        }
    });
    for (auto& t : workers) t.join();
    return count() != 4000 || tries() != 3;
}
EOF

reject() {
    printf '%s\n' '#define EXPORT extern "C" __attribute__((export_name("f")))' "$2" > "$tmp/bad.cpp"
    if "$cc" --emit-macho=arm64-macos "${flags[@]}" "-O$level" "$tmp/bad.cpp" -o "$tmp/bad.o" > "$tmp/log" 2>&1; then
        echo "unexpectedly accepted $2" >&2
        exit 1
    fi
    grep -Fq -- "$1" "$tmp/log" || { cat "$tmp/log"; exit 1; }
    test ! -e "$tmp/bad.o"
}
for level in 0 3; do
    for target in arm64-macos arm64-ios-simulator arm64-ios; do
        "$cc" "--emit-macho=$target" "${flags[@]}" "-O$level" "$tmp/module.cpp" -o "$tmp/module.o"
        xcrun nm -uj "$tmp/module.o" > "$tmp/imports"
        grep -qx _hypercc_macho_exception_slot "$tmp/imports"
        if grep -E 'cxa|Unwind|personality|tlv' "$tmp/imports"; then exit 1; fi
        xcrun otool -tv "$tmp/module.o" > "$tmp/code"
        grep -q ldaxr "$tmp/code"
        grep -q stlxr "$tmp/code"
        if grep -E '[[:space:]](cas[a-z]*|ldadd[a-z]*|stadd[a-z]*|swp[a-z]*)[[:space:]]|[[:space:]][wx]18([^0-9]|$)' "$tmp/code"; then exit 1; fi
        if [[ $target == arm64-macos ]]; then
            xcrun clang++ -arch arm64 -std=c++17 "-O$level" -Wall -Wextra -Werror -fno-exceptions \
                -c src/os/macos/closed.cpp -o "$tmp/closed.o"
            xcrun clang++ -arch arm64 -std=c++17 "-O$level" -Wall -Wextra -Werror \
                "$tmp/host.cpp" "$tmp/closed.o" "$tmp/module.o" -o "$tmp/test"
            "$tmp/test"
        fi
    done
    reject 'strict noexcept' 'EXPORT int f() { throw 1; }'
    reject 'strict noexcept' 'EXPORT int f() noexcept(false) { return 1; }'
    reject 'user imports' 'extern "C" int g() __attribute__((import_name("g"))); EXPORT int f() noexcept { return g(); }'
    reject 'pointer results' 'EXPORT void* f() noexcept { return nullptr; }'
    reject 'flat C signature' 'EXPORT int f(int (*p)()) noexcept { return p(); }'
    reject 'flat C signature' 'struct A { virtual int g(){return 1;} }; EXPORT int f(void* p) noexcept {return static_cast<A*>(p)->g();}'
    reject 'host threading' 'extern int __ftl_threaded; EXPORT int f() noexcept { return __ftl_threaded; }'
    reject TLS 'thread_local volatile long x; EXPORT long f() noexcept { try { throw 1; } catch (...) { return x; } }'
    reject 'terminate handlers' $'#include <exception>\nvoid h() { __builtin_trap(); } EXPORT void f() noexcept { std::set_terminate(h); }'
    reject 'atomic operation' $'#include <atomic>\nEXPORT int f(int* p) noexcept { return std::atomic_ref<int>(*p).fetch_add(1); }'
    reject '__ftl_mutex_trylock' $'#include <mutex>\nEXPORT int f() noexcept { static std::mutex m; return m.try_lock(); }'
done
echo "Mach-O private exception tests passed"
