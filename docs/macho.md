# Native arm64 Mach-O objects

The experimental `--emit-macho` mode of the Apple silicon hypercc build produces one Apple-linkable `MH_OBJECT`. For C, omit `-c`, which normally produces a serialized compiler unit. [Native C++ objects](#native-c-objects) use `--abi=itanium -c`.

## Build the compiler

Run from the repository root on Apple silicon with the upstream 0.5.10 macOS compiler in `$SEED`. Check the seed against [checksums.txt](../checksums.txt) before running it.

```sh
mkdir -p build/gen
"$SEED" -std=c++23 -O3 src/tools/mkembed.cpp -o build/mkembed
build/mkembed src build/gen a64-macos
"$SEED" -std=c++23 -O3 -DFTL_ARCH_A64 -DFTL_OS_MACOS -Isrc -Ibuild/gen src/tools/mkimage.cpp -o build/mkimage
build/mkimage build/gen/libimage.bin build/gen/libimage_embed.cpp
"$SEED" -std=c++23 -O3 -Wall -Wextra -Wno-unused-parameter -DFTL_ARCH_A64 -DFTL_OS_MACOS -Isrc -Ibuild/gen src/unity.cpp -o build/hypercc
bash tests/macho.sh build/hypercc
```

## Export functions from unmodified C

Use `--export-all-c` for one C file whose external functions and data must
be visible to a Clang peer. This mode uses native callback addresses and
supports variadic entry points with fixed arguments in registers and one
spare integer register. Link the Darwin adapter once, as in
[closed C modules](#closed-c-modules). The bundled runtime and loader
limitations still apply. Omit `--export` and `export_name`. Weak function
overrides, weak data imports, user TLS and custom sections are rejected.

```sh
build/hypercc --emit-macho=arm64-macos --export-all-c -O3 module.c -o module.o
bash tests/export-all-c.sh arm64-macos build/hypercc
bash tests/export-all-c.sh arm64-ios-simulator build/hypercc
```

### Freestanding named exports

Use one `--export=name` per external C definition with a fixed prototype.
For example, `hypercc --emit-macho=arm64-ios-simulator --export=checksum checksum.c -o checksum.o`
exposes `checksum` under its C name. The usual signature and data restrictions
below still apply. This option rejects old-style K&R definitions, inline-only
definitions, weak symbols, assembly labels and bundled runtime replacements.
Keep `export_name` for renamed exports and C++ modules.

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

Use `arm64-ios` for device objects, `arm64-ios-simulator` for Simulator objects (both minimum iOS 16) and `arm64-macos` for macOS (minimum 11). The compiler records the platform and minimum in `LC_BUILD_VERSION`. The object leaves the SDK field at zero. The final linker supplies the SDK version.

## Native frames and stack protection

Apple arm64 objects default to `-funwind-tables` and `-fstack-protector`.
The compiler emits Darwin `__LD,__compact_unwind` records for framed
functions and leaves. Regular protection covers surviving stack allocations
of at least eight bytes. `-fstack-protector-strong` covers smaller allocations
too. Protected functions use the platform's `__stack_chk_guard` and
`__stack_chk_fail`. Use `-fno-stack-protector` to opt out.
`-fstack-protector-all` and `-fasynchronous-unwind-tables` are unsupported.

Frame tables support stack walks. The exception rules depend on the source
language and ABI. Native C rejects `-fexceptions`. Run
`bash tests/native-frames.sh build/hypercc apple` on Apple silicon to
inspect objects and exercise stack walks and guard failures.

## Freestanding C limits

Declare all arguments of every imported function. Apple packs narrow stack arguments differently from the compiler's internal convention. Calls with a mismatched argument count are rejected. The compiler also rejects virtual dispatch and attempts to export runtime function addresses.

- This mode changes the object writer and program roots. It retains the macOS frontend, built-in headers and predefined macros. Use explicit C declarations and link the platform libraries in the host.
- Use scalar numbers and data pointers. Keep any arguments passed on the stack eight bytes wide. No aggregate or variadic ABI, function pointer parameters or results, callback casts, C++ runtime, TLS, constructors, debug information or exception cleanup.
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

## Closed C modules

Use `--macho-closed` with C sources for private static data and callback tables.
Compile the entire module in one invocation and link the Apple adapter once.

```sh
build/hypercc --emit-macho=arm64-macos --macho-closed --export=compute -O3 module.c -o module.o
xcrun clang -arch arm64 -c host.c -o host.o
xcrun clang++ -arch arm64 -std=c++17 -fno-exceptions host.o module.o src/os/macos/closed.cpp -o host
bash tests/macho-closed-c.sh build/hypercc
```

Exports take arithmetic values up to eight bytes or pointers to those values.
Return an arithmetic value or `void`. Keep ownership, structures and callbacks
inside the module. User imports, arbitrary TLS, pointer results and native
callbacks are rejected. Private data must fit in less than 8 MiB.

Internal function pointers, including addresses of supported library functions,
use dispatcher IDs. C can store these in opaque `void *` slots and use `-1` as a
sentinel. Calling an unknown ID traps. Never encode a callback in a host buffer
or integer. The compiler cannot validate the contents of host buffers.

Only selected runtime helpers are supported. The bundled POSIX layer converts
file flags, locking requests, file metadata and error numbers for Darwin.
The adapter supplies thread-local storage for the translated `errno`. The host
heap backs allocation. Failed nonzero `malloc`, `calloc`, `realloc` and
`aligned_alloc` requests set the module's `errno` to `ENOMEM`. Invalid
alignment sets `EINVAL`. Default-attribute `pthread_create` uses a private
compiler trampoline and supports `pthread_join`. Other thread attributes return
`EINVAL`. Join workers before unloading the module and serialize host entry
unless the module supplies its own synchronization. Dynamic extension loading
is disabled. `dlopen` and `dlsym` fail with a diagnostic available via `dlerror`.

For example, Expo SQLite's `loadExtensionAsync` and `loadExtensionSync` cannot
load native extensions in a closed module. Enabling extension loading in SQLite
does not change that restriction. Keep update hooks and changeset conflict
handlers inside the module. Return event data through caller-owned buffers.
Registering a Swift function pointer directly requires a separate native bridge.

## Closed C++ modules

Add `--macho-closed` for a self-contained algorithm that needs static storage, internal function pointers or a subset of the bundled containers. Compile every translation unit in one invocation. For example, with the compiler built as above and a C caller in `host.c`:

```sh
build/hypercc --emit-macho=arm64-macos --macho-cxx --macho-closed \
  -std=c++23 -O3 module.cpp helpers.cpp -o module.o
xcrun clang -arch arm64 -c host.c -o host.o
xcrun clang++ -arch arm64 -std=c++23 -fno-exceptions -O3 \
  -fvisibility=hidden -c src/os/macos/closed.cpp -o closed.o
xcrun clang++ -arch arm64 host.o module.o closed.o -Wl,-dead_strip -o host
```

For iOS, change the emitter target and compile the adapter and caller with Apple's matching SDK and deployment target. Link the adapter once. The host provides process startup and libSystem. The adapter handles delayed frees during container growth, assertion and termination diagnostics, and standard output/error routing. Only use ordinary scalar or pointer formatting arguments. Other streams and general I/O are unsupported.

- Use `extern "C"` definitions with `export_name`, scalar or void results, and scalar or flat data-buffer parameters. The caller owns all buffers. Never encode a callback or C++ object in a buffer or integer. Internal function pointers are dispatcher IDs. Unknown IDs trap. The compiler cannot validate the contents of host buffers.
- Closed C++ rejects type-changing `std::bit_cast` and `__builtin_bit_cast` operations involving function pointers, including those in arrays and aggregate fields. This check covers typed casts. Byte copies, aliasing and the contents of host buffers remain the caller's responsibility.
- The mode undefines `__cpp_exceptions` and `__EXCEPTIONS` and rejects programs requiring the exception runtime, even if an exception path would be optimized out. Bundled library failures that would throw terminate instead. No user imports, custom terminate handlers, virtual calls, module TLS, global dynamic initialization or C++ unwinding.
- Private data, including string literals, uses a local Mach-O section symbol and must fit in less than 8 MiB. Alignment above 16 KiB is unsupported. Only a limited set of runtime helpers is accepted. Keep memory ownership inside the module.
- Bundled float and double calls to `sin`, `cos` and `tan` resolve to the matching libSystem functions.
- Plain atomic loads and stores and 32/64-bit compare-exchange are supported. Compare-exchange uses an exclusive load/store loop on all three targets. Other read-modify-write operations are rejected. This keeps the device code compatible with iOS 16 CPUs without LSE.
- Serialize calls into a module in the host. The compiler rejects references to the executable's thread flag because host threads bypass its startup hooks. The adapter uses a pthread key for delayed frees so a host destructor can call an export during thread teardown. Aligned allocations round up with overflow checking before calling Darwin.

The [regression test](../tests/macho-closed.sh) builds a complete module and caller at both optimization levels and checks rejected inputs.

### Private exceptions

Add `--macho-exceptions` to the closed module command above to keep C++ exception support enabled. Every export must be explicitly `extern "C"` and `noexcept`. Use scalar arguments or pointers to scalar buffers. Opaque `void*` arguments and pointer results are rejected. For example:

```cpp
static int positive(int n) {
    if (n < 0) throw n;
    return n;
}
extern "C" __attribute__((export_name("checked"))) int checked(int n) noexcept {
    try { return positive(n); }
    catch (int) { return 0; }
}
```

Keep all C++ objects, virtual calls, throws, catches and rethrows inside the single compiled unit. The compiler uses its own exception flags and type IDs. The adapter owns per-thread storage keyed by module-local symbols. An exception escaping a `noexcept` boundary aborts the process. No native unwinding, custom termination handlers, arbitrary thread-local variables, stream capture or cross-compiler C++ ABI is provided.

The host can call independent exports concurrently. Synchronize shared application state separately. The runtime enables atomic reference counts, uses exclusive instructions for 64-bit fetch-add, and routes ordinary mutex lock/unlock and function-local static initialization through Darwin. Avoid code requiring teardown of static objects, thread creation or dynamic unloading. The host still owns startup and exit. Allocation failure can abort.

Library support depends on which runtime helpers remain after optimization. Calls such as `vector::at`, `vector::reserve` and `std::stoi` can require unsupported string or TLS helpers. The adapter does not implement `try_lock`, recursive or shared mutexes, condition variables or `std::call_once`. Check each optimization level you intend to use.

The [exception regression](../tests/macho-exceptions.sh) covers concurrent nested throws, rethrows, destructor cleanup, contended static initialization with two failed attempts, uncaught termination and invalid exports at both optimization levels.

## Native C++ objects

`--abi=itanium -c` compiles one C++ file to an arm64 Mach-O object that links with Clang++ objects directly. No `extern "C"`, `export_name` or adapter library is involved. Names, class layouts, calls, vtables and type information follow the platform's Itanium C++ ABI.

```sh
sdk=$(xcrun --show-sdk-path)
build/hypercc --abi=itanium -c -std=c++20 -O3 -stdlib=libc++ -isysroot "$sdk" part.cpp -o part.o
xcrun clang++ -std=c++20 main.cpp part.o -o app
bash tests/macho-itanium.sh build/hypercc
```

The target is macOS 11 unless `--emit-macho=arm64-ios-simulator` or `--emit-macho=arm64-ios` selects iOS 16. Pass that platform's SDK with `-isysroot`.

`-stdlib=libc++` compiles the SDK's own libc++ and C headers, so `std::string`, `std::vector` and the rest have the platform's layout and names. Without it the bundled library is used. Its classes have a private layout. Naming one in an external signature is an error, but **a bundled container inside a class that other files also use is not detected**. Use `-stdlib=libc++` whenever a shared class has a standard-library member.

Every external, non-inline definition is exported. To export only some, repeat `--export=` with the native name, for example `--export=_ZN4Node3addEPS_m`. The name also selects the overload, and inline functions can be exported this way.

What works, in both directions with Clang++:

- Free functions, overloads, methods, constructors, destructors, operators, references, enumerations and data, including static members.
- Classes by value: floating-point aggregates, small aggregates in registers, large and non-trivial classes by address, and Apple's packed stack arguments.
- Function pointers. A pointer is the function's real address.
- Member functions as template arguments, called as `(object.*Member)()`.
- Direct variadic calls, including the C library. A variadic definition needs all fixed parameters in registers and one spare integer register.
- Single and multiple inheritance, virtual calls, thunks, covariant results, deleting destructors, `dynamic_cast` and `typeid`. The file with a class's key function owns its table.
- Dynamic initialization, thread-safe local statics and destruction at exit through the C++ runtime. `new` and `delete` call the program's operators.

### Native C++ exceptions

By default, supported frames run local destructors and clean up partially
constructed objects when a peer throws. An exception escaping `noexcept`
terminates the process. Potentially throwing cleanups are rejected.

Add `-fexceptions` for native throws and handlers. Supported throws include
fundamental arithmetic values such as `int` and, with SDK libc++, direct
constructions such as `std::logic_error("message")` and
`std::bad_array_new_length()`. With SDK libc++ the supported handlers are
`catch (std::exception&)`, `catch (const std::exception&)` and `catch (...)`.
Arbitrary class throws, C++ rethrows and function try blocks are unsupported.

`-fno-exceptions` disables native C++ cleanup in plain C++ even with unwind
tables. Keep exceptions from crossing such calls. `-fexceptions` conflicts
with `-fno-unwind-tables`.

### Other native C++ limits

- The compiler rejects virtual bases, pointers to members across files, pointers to member functions as runtime values, variadic calls through pointers, `thread_local`, SIMD vectors by value, and `::delete` of a polymorphic object.
- Inline variables and static locals of inline functions are private to each object. The compiler rejects uses of mutable shared instances. Define shared state once in a separate implementation file.
- Implicit template instantiations stay private. An undefined function template specialization cannot be named.
- libc++ headers parse without `__clang__`. Some constructs in other headers can still fail to compile.
- One file per invocation, without debug information.

Run `bash tests/macho-itanium.sh HYPERCC` and
`bash tests/macho-variadic.sh HYPERCC` for direct C++ peer coverage.
`bash tests/itanium-boundaries.sh HYPERCC` checks exceptions, cleanup,
`noexcept` termination and variadic calls with Clang peers.
See [Objective-C objects](objc.md) for mixed-language files.

The code is split by target. `src/front/itanium.cpp` holds names, tables and type information. `src/ir/itanium_abi.cpp` assigns arguments and results to registers. The Mach-O writer adds relocations.
