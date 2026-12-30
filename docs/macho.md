# Native arm64 Mach-O objects

The experimental `--emit-macho` mode of the Apple silicon hypercc build compiles a freestanding C module to one Apple-linkable `MH_OBJECT`. The usual `-c` still produces a serialized compiler unit. Do not combine these modes.

## Build the compiler

Run from the repository root on Apple silicon with the upstream 0.5.6 macOS compiler in `$SEED`. Check the seed against [checksums.txt](../checksums.txt) before running it.

```sh
mkdir -p build/gen
"$SEED" -std=c++23 -O3 src/tools/mkembed.cpp -o build/mkembed
build/mkembed src build/gen a64-macos
"$SEED" -std=c++23 -O3 -DFTL_ARCH_A64 -DFTL_OS_MACOS -Isrc -Ibuild/gen src/tools/mkimage.cpp -o build/mkimage
build/mkimage build/gen/libimage.bin build/gen/libimage_embed.cpp
"$SEED" -std=c++23 -O3 -Wall -Wextra -Wno-unused-parameter -DFTL_ARCH_A64 -DFTL_OS_MACOS -Isrc -Ibuild/gen src/unity.cpp -o build/hypercc
bash tests/macho.sh build/hypercc
```

## Link a callback

```c
// module.c
extern int adjust(int) __attribute__((import_name("host_adjust")));
__attribute__((export_name("native_callback")))
int callback(int x) { return adjust(x + 1); }
```

```sh
build/hypercc --emit-macho=arm64-ios-simulator -O3 module.c -o module.o
xcrun vtool -show-build module.o
xcrun otool -rv module.o
xcrun libtool -static -o libmodule.a module.o
```

Link the archive into an arm64 Simulator target that defines `int host_adjust(int)`. In that target declare `extern int native_callback(int);` and take its address to register a callback. For a C++ caller, give both declarations C linkage. The linker resolves the address of the exported wrapper and the branches to the host. Internal function IDs are private to the compiler.

Use `arm64-ios` for device objects, `arm64-ios-simulator` for Simulator objects (both minimum iOS 16) and `arm64-macos` for macOS (minimum 11). The compiler records the platform and minimum in `LC_BUILD_VERSION`. The SDK field is zero because the emitter does not consume Apple SDK headers. The final linker supplies the SDK version.

## Limits

Declare all arguments of every imported function. Apple packs narrow stack arguments differently from the compiler's internal convention. Calls with a mismatched argument count are rejected. The compiler also rejects virtual dispatch and attempts to export runtime function addresses.

- This mode changes the object writer and program roots. It retains the macOS frontend, built-in headers and predefined macros. Use explicit C declarations and link the platform libraries in the host.
- Use scalar numbers and data pointers. Keep any arguments passed on the stack eight bytes wide. No aggregate or variadic ABI, function pointer parameters or results, callback casts, C++ runtime, TLS, constructors, debug information or exception unwinding.
- Callbacks work from the host into a named export. The module cannot call a native function pointer through a struct field, pointer or other indirection. The compiler rejects reachable ID dispatchers before optimization, including calls that return void.
- The module cannot access global storage, including the executable runtime's `errno`. Return an explicit error code from a named host import or have the host write the result through a data pointer.
- Some iOS 16 devices lack Arm Large System Extensions (LSE). The device mode rejects atomic exchange, fetch-add, bitwise operations and compare-and-swap that require LSE. Plain atomic loads and stores remain available. This restriction does not apply to Apple silicon Simulator or macOS objects.
- `run` and `--diff-opt` require executables and reject `--emit-macho`.
- Code must fit in one text section smaller than 128 MiB. Data references including string literals, static storage and jump tables that need fixups are rejected. Only named external calls with the default import module are supported.
- The archive step uses Apple's `libtool`. A platform linker is still required to produce a dynamic library or app. Only the host owns process startup and shutdown.

## Freestanding C++ experiment

Add `--macho-cxx` to opt in to C++ source files. Each host import and export must have explicit C linkage. Use only arithmetic types up to eight bytes, pointers to those types or `void*`, and optionally a `void` result. Keep classes, references, enums, templates and overloads inside the module. Each export is a root. Only its reachable code needs to fit the freestanding subset.

```cpp
// number.cpp
#include <cmath>
namespace detail {
template<class T> T integer(T value) { return std::trunc(value); }
}
extern "C" __attribute__((export_name("integer_part")))
double number(double x) { return detail::integer(x); }
```

```sh
build/hypercc --emit-macho=arm64-macos --macho-cxx -O0 number.cpp -o number.o
xcrun nm -g number.o
bash tests/macho-cxx.sh build/hypercc
```

The arm64 lowering can materialize direct reads of immutable floating constants and emit hardware rounding for the built-in double `trunc`. Taking a constant's address still needs storage. The existing text-only, runtime, initialization, TLS and function-ID restrictions apply at both optimization levels. A library helper may disappear at `-O3` and fail at `-O0`. Never unwind across this boundary or pass native C++ objects through opaque pointers.
