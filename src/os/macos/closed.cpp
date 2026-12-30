// MIT License, see LICENSE
// Build with Apple Clang and link once per host. No hypercc C++ types cross here.
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <pthread.h>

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
