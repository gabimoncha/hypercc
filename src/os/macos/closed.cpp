// MIT License, see LICENSE
// Build with Apple Clang and link once per host. No hypercc C++ types cross here.
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <pthread.h>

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
