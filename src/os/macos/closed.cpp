// MIT License, see LICENSE
// Build with Apple Clang and link once per host. No hypercc C++ types cross here.
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <os/lock.h>
#include <pthread.h>
#include <time.h>

// The private chrono implementation numbers clocks as in macos_sys.h.
extern "C" long hypercc_macho_clock_gettime(long id, long* out) noexcept {
    constexpr clockid_t clocks[] = {CLOCK_REALTIME, CLOCK_MONOTONIC, CLOCK_PROCESS_CPUTIME_ID,
        CLOCK_THREAD_CPUTIME_ID, CLOCK_MONOTONIC_RAW, CLOCK_REALTIME, CLOCK_MONOTONIC, CLOCK_MONOTONIC};
    if (id < 0 || id >= 8) return -EINVAL;
    timespec ts{};
    if (clock_gettime(clocks[id], &ts)) return -errno;
    out[0] = ts.tv_sec;
    out[1] = ts.tv_nsec;
    return 0;
}

extern "C" int hypercc_macho_create(unsigned long* out, const void* attr, long id, void* arg,
                                    void* (*dispatch)(long, void*)) noexcept {
    // The bundled attribute layout is private. Only default attributes
    // can be passed through without translating scheduling and stack state.
    if (attr) return EINVAL;
    struct Task {
        long id;
        void* arg;
        void* (*run)(long, void*);
    };
    auto* task = new (std::nothrow) Task{id, arg, dispatch};
    if (!task) return 11; // bundled EAGAIN
    pthread_t thread;
    int rc = pthread_create(&thread, nullptr, [](void* data) -> void* {
        Task t = *static_cast<Task*>(data);
        delete static_cast<Task*>(data);
        return t.run(t.id, t.arg);
    }, task);
    if (rc) {
        delete task;
        return rc == EAGAIN ? 11 : rc;
    }
    *out = reinterpret_cast<unsigned long>(thread);
    return 0;
}

extern "C" int hypercc_macho_join(unsigned long thread, void** result) noexcept {
    int rc = pthread_join(reinterpret_cast<pthread_t>(thread), result);
    return rc == EDEADLK ? 35 : rc; // bundled EDEADLK
}

// The bundled POSIX layer translates Darwin errors to its own errno values.
extern "C" int* hypercc_macho_errno() noexcept {
    static thread_local int value;
    return &value;
}

extern "C" int hypercc_macho_gettid() noexcept {
    return static_cast<int>(pthread_mach_thread_np(pthread_self()));
}

extern "C" int hypercc_macho_trylock(os_unfair_lock_t lock) noexcept {
    return os_unfair_lock_trylock(lock);
}

extern "C" void hypercc_macho_flush() noexcept {
    std::fflush(stdout);
}

// Native extension entry points cannot be represented by private dispatcher IDs.
static thread_local bool loader_error;
extern "C" void* hypercc_macho_dlopen(const char*, int) noexcept { loader_error = true; return nullptr; }
extern "C" void* hypercc_macho_dlsym(void*, const char*) noexcept { loader_error = true; return nullptr; }
extern "C" int hypercc_macho_dlclose(void*) noexcept { loader_error = true; return -1; }
extern "C" char* hypercc_macho_dlerror() noexcept {
    if (!loader_error) return nullptr;
    loader_error = false;
    static thread_local char error[] = "dynamic loading disabled in closed modules";
    return error;
}

// A function-local static's fast path reads its guard with LDAR. Zero
// permits initialization, negative means busy, positive means complete.
namespace {
pthread_mutex_t guard_lock = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t guard_changed = PTHREAD_COND_INITIALIZER;

void publish_guard(long* guard, long value) noexcept {
    if (pthread_mutex_lock(&guard_lock)) std::abort();
    __atomic_store_n(guard, value, __ATOMIC_RELEASE);
    if (pthread_cond_broadcast(&guard_changed) || pthread_mutex_unlock(&guard_lock)) std::abort();
}
}

extern "C" int hypercc_macho_guard_acquire(long* guard) noexcept {
    if (pthread_mutex_lock(&guard_lock)) std::abort();
    long value;
    while ((value = __atomic_load_n(guard, __ATOMIC_ACQUIRE)) < 0)
        if (pthread_cond_wait(&guard_changed, &guard_lock)) std::abort();
    if (!value) __atomic_store_n(guard, -1L, __ATOMIC_RELEASE);
    if (pthread_mutex_unlock(&guard_lock)) std::abort();
    return !value;
}

extern "C" void hypercc_macho_guard_release(long* guard, long* sequence) noexcept {
    publish_guard(guard, __atomic_add_fetch(sequence, 1L, __ATOMIC_RELAXED));
}

extern "C" void hypercc_macho_guard_abort(long* guard) noexcept {
    publish_guard(guard, 0);
}

extern "C" void* hypercc_macho_exception_slot(const void* key) noexcept {
    // Keep addresses stable across nested throws. One pthread key per adapter
    // avoids consuming six system keys per module and permits late reentry.
    struct Slot {
        const void* key;
        Slot* next;
        alignas(8) unsigned char storage[8];
    };
    static pthread_key_t slots;
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    if (pthread_once(&once, [] {
            if (pthread_key_create(&slots, [](void* p) {
                    while (auto* slot = static_cast<Slot*>(p)) {
                        p = slot->next;
                        std::free(slot);
                    }
                })) std::abort();
        })) std::abort();
    auto* head = static_cast<Slot*>(pthread_getspecific(slots));
    for (auto* s = head; s; s = s->next)
        if (s->key == key) return s->storage;
    auto* slot = static_cast<Slot*>(std::calloc(1, sizeof(Slot)));
    if (!slot || pthread_setspecific(slots, slot)) std::abort();
    slot->key = key;
    slot->next = head;
    return slot->storage;
}

extern "C" void* hypercc_macho_aligned_alloc(std::size_t alignment, std::size_t size) noexcept {
    if (!alignment || (alignment & (alignment - 1))) return nullptr;
    if (alignment <= alignof(std::max_align_t)) return std::malloc(size);
    // Darwin requires a whole number of aligned units, including for
    // operator new(size, align_val_t) where the caller has no such constraint.
    std::size_t rounded;
    if (__builtin_add_overflow(size, alignment - 1, &rounded)) return nullptr;
    return std::aligned_alloc(alignment, rounded & ~(alignment - 1));
}

// Publish only allocation errors to the module. A successful allocation
// or an implementation-defined null result for zero bytes preserves errno.
static void* allocation_result(void* p, bool nonzero) noexcept {
    if (!p && nonzero) *hypercc_macho_errno() = ENOMEM;
    return p;
}

extern "C" void* hypercc_macho_malloc(std::size_t n) noexcept {
    return allocation_result(std::malloc(n), n != 0);
}

extern "C" void* hypercc_macho_calloc(std::size_t count, std::size_t n) noexcept {
    return allocation_result(std::calloc(count, n), count && n);
}

extern "C" void* hypercc_macho_realloc(void* p, std::size_t n) noexcept {
    return allocation_result(std::realloc(p, n), n != 0);
}

extern "C" void* hypercc_macho_c_aligned_alloc(std::size_t alignment, std::size_t n) noexcept {
    if (!alignment || (alignment & (alignment - 1))) {
        *hypercc_macho_errno() = EINVAL;
        return nullptr;
    }
    return allocation_result(hypercc_macho_aligned_alloc(alignment, n), n != 0);
}

extern "C" void hypercc_macho_free_later(void* p) noexcept {
    // Container growth can still be reading an argument in the old allocation.
    // Host destructors can call back after C++ thread-local destruction.
    // pthreads clears the slot before cleanup and can run it again if reused.
    static pthread_key_t pending;
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    if (pthread_once(&once, [] {
            if (pthread_key_create(&pending, std::free)) std::abort();
        })) std::abort();
    void* previous = pthread_getspecific(pending);
    if (pthread_setspecific(pending, p)) std::abort();
    std::free(previous);
}

extern "C" [[noreturn]] int hypercc_macho_assert(const char* expr, const char* file, int line) noexcept {
    std::fprintf(stderr, "%s:%d: assertion failed: %s\n", file, line, expr);
    std::abort();
}

extern "C" [[noreturn]] void hypercc_macho_terminate(const char* name, const char* what) noexcept {
    std::fprintf(stderr, "hypercc: terminating: %s %s\n", name ? name : "", what ? what : "");
    std::abort();
}

extern "C" int hypercc_macho_vfprintf(void* stream, const char* format, va_list args) noexcept {
    // The bundled FILE* values are descriptor + 1, never Darwin FILE pointers.
    if (stream == reinterpret_cast<void*>(2)) return std::vfprintf(stdout, format, args);
    if (stream == reinterpret_cast<void*>(3)) return std::vfprintf(stderr, format, args);
    std::abort();
}
