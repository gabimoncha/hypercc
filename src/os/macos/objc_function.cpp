// MIT License, see LICENSE
// Build once with Apple Clang++. Only the two native addresses cross this
// boundary. libc++ copies a stack block and releases it with its last owner.
#include <functional>

extern "C" void hypercc_macho_call_block(void (*target)(std::function<void()>), void (^block)()) noexcept {
    target(block);
}
