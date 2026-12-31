# Apple silicon and arm64 iOS

The [Apple silicon compiler](../macho.md) is experimental and runs on macOS 11 or later. It has less test coverage than x86-64 Linux. Intel Macs are unsupported.

- The default output is an ad hoc signed macOS Mach-O executable. The `-c` option still writes a serialized unit for a later hypercc link.
- The [native C object mode](../macho.md) writes a relocatable Mach-O object. Select `--emit-macho=arm64-macos`, `--emit-macho=arm64-ios` or `--emit-macho=arm64-ios-simulator`. iOS targets require version 16 or later. Use Apple's linker for the final app or library.
- Programs see the compiler's built-in C library. Linux-only calls such as `epoll` and `inotify` are compile errors. The experimental Objective-C object mode reads Foundation, UIKit and Dispatch declarations from the SDK passed with `-isysroot`.
- `int64_t` is `long`. Apple's headers use `long long`. The size of `long double` is 8 bytes.
- The driver does not consume other compilers' objects or write dylibs directly. There is no `-S` listing. For executables, `-g` writes the symbol table and types without function or line information.
- `<arm_neon.h>` provides a scalar-backed f32/f64 subset (`vld1q`, `vst1q`, `vceqq`, `vandq`, `vminvq`, `vreinterpretq`, `vmulq_laneq`, `vfmaq_laneq`) with hardware FMA and compile-time lane bounds checks.
- Use `float` and `double` for scalar NEON operands in C++. The global `float32_t` and `float64_t` aliases are C-only to preserve the standard library's distinct extended floating-point types.
- Executables can open dylibs with [`dlopen`](../shared-libraries.md).
