# Build from source

## Experimental Itanium C++ objects

Use the Linux x86-64 compiler or either Android compiler below. This
mode compiles each C++ source to a PIC ELF relocatable object with native
code, C++ names and relocations. Ordinary Linux `-c` still writes serialized
translation units. Use the platform C++ linker for the final program.

```bash
build/hypercc --abi=itanium -std=c++23 -O3 -c tests/itanium.cpp -o build/native.o
clang++ -std=c++23 -O3 tests/itanium-peer.cpp build/native.o -o build/peer
build/peer
bash tests/itanium.sh build/hypercc
# With ANDROID_NDK_HOME set, exercise Bionic and NDK libc++ on Linux too.
bash tests/itanium.sh build/hypercc-x64-android
QEMU_AARCH64=/path/to/qemu-aarch64 bash tests/itanium.sh build/hypercc-a64-android
```

Use non-template free functions, methods, constructors and destructors. Pass
scalar values, pointers and references. Integers of 32 or 64 bits and
pointers may spill to the stack. On Android arm64 keep exceptions on one
side of every call, including callbacks, allocation failures and `typeid`
of a null pointer. The native unwind support below requires x86-64 ELF.

### Native x86-64 frames and exceptions

`--abi=itanium -c` emits synchronous `.eh_frame` records by default on
x86-64. A peer exception can unwind through supported frames. The compiler
emits cleanup for local objects, partial construction and failed local
static initialization. An exception escaping `noexcept` calls the host's
terminate handler. Potentially throwing cleanups are rejected.

Add `-fexceptions` to throw supported fundamental arithmetic values such as
`int`. Catch them in the platform C++ peer. Native ELF catch handlers,
rethrows and arbitrary class throws are unsupported. With `-fno-exceptions`,
request `-funwind-tables` explicitly for stack walks. That combination
omits C++ exception cleanup. Do not let exceptions cross those calls.
`-fexceptions` conflicts with `-fno-unwind-tables`.

For Android x86-64 C objects, pass `-funwind-tables` explicitly. Native C
rejects `-fexceptions`. Both C and C++ accept `-fstack-protector`,
`-fstack-protector-strong` and `-fno-stack-protector`. Regular protection
covers surviving local allocations of at least eight bytes. Strong covers
smaller allocations too. The guard comes from thread-local storage and
Bionic supplies `__stack_chk_fail`. Native ELF support for
`-fstack-protector-all` is limited to Android x86-64 relocatable objects.
Android arm64 rejects requests for stack protection or unwind tables.
Native objects reject `-fasynchronous-unwind-tables`.

### Classes, ownership and type information

A class with public single inheritance can cross the boundary in both
directions. Either compiler can define it, derive from it, call it, cast it
and delete it.

```bash
bash tests/itanium-vtable.sh build/hypercc
bash tests/itanium-vtable.sh build/hypercc-x64-android
QEMU_AARCH64=/path/to/qemu-aarch64 bash tests/itanium-vtable.sh build/hypercc-a64-android
```

Objects hold a real vtable pointer. The object that defines the key
function, the first virtual function that is neither pure nor inline, emits
strong `_ZTV`, `_ZTI` and `_ZTS` symbols. Other objects import them. A class
without a key function gets weak definitions everywhere. `new` and `delete`
call the host's operators, `typeid` and `dynamic_cast` on pointers use its
C++ runtime, and `delete` goes through the deleting destructor.

These are rejected: multiple, virtual and non-public inheritance, a
non-polymorphic base of a polymorphic class, bases from the standard library,
covariant returns that adjust a pointer, a `dynamic_cast` to a reference,
nothrow `new`, `typeid` of pointers and enumerations, and global objects that
need a constructor call, which includes every polymorphic one.
Members of template classes stay private to the object that uses them.
`type_info::hash_code` differs from the host library's.

### Shared records and containers

Both compilers must agree on every record that crosses the boundary. These
library classes have one layout in both. Share them by reference or inside a
record or polymorphic class, if their elements can be shared too. Either side
may grow or free them.

- `std::vector`, except `vector<bool>`
- `std::array`, `std::pair`, `std::initializer_list` and dynamic `std::span`
- `std::unique_ptr` with the default deleter
- `std::atomic` of 1, 2, 4 or 8 bytes
- `std::string_view` with NDK libc++. Linux libstdc++ orders it differently.

Exported and imported signatures, virtual functions and their records are
checked. Other library classes are rejected there, including `std::string`,
`std::optional`, `std::function`, maps, locks and `FILE`. They work inside
the module. Keep functions that take them static or in an anonymous
namespace. A user class behind a pointer field is treated as private to one
side and is not checked.

The environment, `errno`, `exit`, `atexit` and `rand` belong to the host.
Shared state always synchronizes. Paths that print through hypercc's own
stdio are rejected. Keep dynamically initialized local statics out of
interfaces that lack native cleanup support.

Variables normally stay private. Explicit visibility on external definitions
or `-fvisibility=hidden` can expose native data symbols. Mutable inline
variables, inline static members and statics in inline functions or
templates are rejected when used, since each
side would update its own copy. Avoid user TLS and general aggregate or
variadic interfaces outside the supported cases below.

### Additional x86-64 Android layout support

For the NDK r27b x86-64 compiler, add `-DHYPERCC_LIBCXX_LAYOUT=1` when
building **both** mkimage and unity.cpp. Regenerate the library image.
This opts into libc++ layout for strings, packed boolean vectors and
shared ownership. The default configuration stays unchanged. This mode
also handles a subset of small trivial records passed by value, including
mixed floating and integer fields, and direct outgoing variadic calls.
With `-fexceptions`, direct throws of selected NDK libc++ exceptions such
as `std::logic_error`, `std::length_error` and `std::bad_alloc` use the host
runtime. Avoid passing objects through erased pointers, where type and
layout checks cannot protect the caller.

For native x86-64 variadic C++ definitions use `--require-sysv-va-list`
with `--abi=itanium -c`. Keep fixed arguments in registers and leave one
integer register free. Test both direct calls and callbacks against the
platform compiler. Constant member-function template arguments are
supported. Runtime member-function pointers remain unsupported.

Run these checks on x86-64 Linux. The Yoga test takes an optional second
argument pointing at the ReactCommon/yoga directory. Otherwise it downloads
the pinned React Native sources.

```bash
bash tests/libcxx-abi.sh build/hypercc-x64-android
bash tests/itanium-yoga.sh build/hypercc-x64-android
bash tests/itanium-boundaries.sh build/hypercc-x64-android
bash tests/native-frames.sh build/hypercc-x64-android android
```

## Android shared libraries

These experimental **hypercc** cross compilers build on Apple silicon and
x86-64 Linux. Set `ANDROID_NDK_HOME` to the NDK root. The C++ shared linker
uses the Clang 18 compiler-rt layout in NDK 27.1.12297006. Run from the
repository root in Bash.

On Apple silicon, use the [verified macOS seed](macho.md#build-the-compiler)
to build both drivers. The NDK can link and inspect the resulting libraries
on the Mac. Run the Linux tests below separately to exercise the generated code.

```bash
set -eu
mkdir -p build
"$SEED" -std=c++23 -O3 src/tools/mkembed.cpp -o build/mkembed
for arch in x64 a64; do
  gen=build/$arch
  build/mkembed src "$gen" "$arch-linux"
  flags=(-std=c++23 -O3 -DHYPERCC_ANDROID -DFTL_OS_LINUX -Isrc -I"$gen")
  if [[ $arch == a64 ]]; then flags+=(-DFTL_ARCH_A64 -fsigned-char); else flags+=(-DFTL_ARCH_X64); fi
  "$SEED" "${flags[@]}" src/tools/mkimage.cpp -o "$gen/mkimage"
  "$gen/mkimage" "$gen/libimage.bin" "$gen/libimage_embed.cpp"
  "$SEED" "${flags[@]}" src/unity.cpp -o "build/hypercc-$arch-android"
done
```

On x86-64 Linux, use GCC 14 or newer. The tests also require GNU binutils,
coreutils and qemu-aarch64 from qemu-user.

```bash
set -eu
mkdir -p build
g++ -std=c++23 -O0 -w src/tools/mkembed.cpp -o build/mkembed
for arch in x64 a64; do
  gen=build/$arch
  build/mkembed src "$gen" "$arch-linux"
  flags=(-std=c++23 -O0 -w -DHYPERCC_ANDROID -DFTL_ARCH_${arch^^} -Isrc -I"$gen")
  g++ "${flags[@]}" src/tools/mkimage.cpp -o "$gen/mkimage"
  "$gen/mkimage" "$gen/libimage.bin" "$gen/libimage_embed.cpp"
  g++ "${flags[@]}" src/unity.cpp -o "build/hypercc-$arch-android"
done
export QEMU_AARCH64="${QEMU_AARCH64:-$(command -v qemu-aarch64)}"
bash tests/android.sh
bash tests/android-cxx.sh
```

For example, build a library with a fixed set of exported C functions.

```bash
build/hypercc-a64-android -shared -O3 --export=address --export=check \
  tests/android.c -o build/libcheck.so
case $(uname -s) in
  Darwin) "$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/darwin-x86_64/bin/llvm-readelf" -Whlrd --dyn-syms build/libcheck.so ;;
  Linux) readelf -Whlrd --dyn-syms build/libcheck.so ;;
esac
```

The compiler emits PIC ELF64 code. Use `--android-object` in place of
`-shared` for a native relocatable object. The shared link runs NDK
`ld.lld` against API 24 libc with 16 KiB segment alignment, immediate binding
and RELRO. Android builds bypass the compiler cache.

### Default Android C mode

Use `--import=NAME` for a declared external C function, or use
`__attribute__((import_name("NAME")))` to bind a local declaration to a
different name. Supply extra DSOs with `--android-lib=/absolute/path/libname.so`.
Each must have a matching SONAME and be packaged by the caller.

Use C input with fixed scalar or pointer arguments and results. Integer
arguments of 32 or 64 bits, pointers and the callback address may spill
to the stack. Floating-point and smaller integer arguments must fit in
registers. Integer arguments and results of 8, 16 and 32 bits
are normalized at native boundaries. Android uses real relocated function
addresses, including in file-scope aggregate initializers. In Android C,
`__builtin_ftl_callback` returns the function pointer unchanged.
The host test links the x64 object with Linux GCC. With `QEMU_AARCH64` set to
the qemu-aarch64 executable, the tests also run the arm64 object in a static
Linux process. The Clang peer in `tests/android-abi.sh` supplies nonzero
upper bits in narrow argument and return registers at both optimization
levels. These are ABI controls. Exercise Bionic separately on Android.

This prototype reuses the Linux frontend and freestanding code generator.
Avoid runtime-dependent features, exceptions, TLS, variadics, dynamic
global initialization, aggregates by value, weak symbols and assembly.
Use explicit imports for Bionic functions, with aliases to avoid builtin names.
Both Android modes reject long double at native boundaries and AArch64
16-byte compare and exchange.

### Experimental Android C runtime

Use `--android-c-runtime --android-object` for C modules needing the host
heap, Bionic errno, file I/O and private runtime TLS. Link with the NDK
Clang driver to supply compiler-rt. The Linux frontend still supplies
its own headers, types and constants. This is a tested subset of the
LP64 interfaces. User TLS, debug information, sanitizers and process startup
remain unsupported.

Add `--export-all-c` to export the external functions and data defined by
one C source, including native callback addresses. Leave out `--export`
and `export_name`. The driver accepts default and hidden visibility and
rejects weak function overrides, weak data imports and custom sections.
On x86-64, user variadic entries accept native integer and floating-point
arguments under the SysV ABI. Keep fixed arguments in registers and leave
one integer register free. The private runtime restrictions below still
apply to bundled wrappers.

```bash
build/hypercc-x64-android --android-object --android-c-runtime --export-all-c \
  -fstack-protector-strong -funwind-tables -O3 module.c -o module.o
bash tests/export-all-c.sh android-x64 build/hypercc-x64-android
```

Pass null attributes to `pthread_create`. The bundled `pthread_attr_t`
has a different layout from Bionic's. The wrapper returns `EINVAL` for
every non-null attribute pointer, including calls through function tables.
Keep the bundled declarations for runtime functions. Incompatible
prototypes and explicit imports bypassing this wrapper are rejected.

Bionic owns environment changes, calendar conversions, time zone selection
and `atexit`, `at_quick_exit` and `pthread_atfork` registration. Use `getenv`,
`setenv`, `putenv`, `unsetenv`, `clearenv` and `tzset`. Read the offset and zone from `localtime_r`'s `struct tm`.
Direct access to `environ`, `timezone`, `daylight` and `tzname` is unsupported.

Thread cancellation, `pthread_tryjoin_np`, thread-specific keys and default
thread attributes are rejected. The bundled versions keep records that Bionic
threads do not use.

The bundled loader cannot open shared libraries on Android. Its `dlopen`
and `dlsym` return null and `dlerror` reports the limitation. Linking
`-ldl` leaves those bundled calls in place. The Linux `-fdlopen` bridge
requires glibc and is unavailable here. SQLite's Unix VFS can expose its
loader callbacks while extension loading still fails. Use
`SQLITE_OMIT_LOAD_EXTENSION` to omit them when building SQLite without
dynamic extensions.

The bundled open, fcntl and mremap wrappers use the Linux kernel ABI.
Fixed callbacks use native addresses. In the default named-export mode,
variadic functions use a private packed argument list, but their addresses
are native entries. Native code can call
one from an erased table, or replace it with a fixed or variadic function of
its own. The arguments must be integers or pointers when native code calls in.
An entry traps if its function reads any other type with `va_arg` or passes its
list on, because the types are unknown there. Calls from the module to native
variadics also accept up to eight floating-point arguments. With more, or with
an argument wider than eight bytes or an aggregate, the call traps before it
reaches a native target. The module's own functions still accept it.
Variadic pointers in exported or imported signatures are still rejected.
Pass them through a fixed function pointer type or `void *`. The tests in
`tests/android-abi.sh` exercise these paths with static Bionic at API 29.

### Isolated Android C++

Pass all C++ sources for one library together with `--android-cxx`. For
example, the following builds a library with a single entry point that
catches a typed exception and returns a scalar.

```bash
build/hypercc-a64-android --android-cxx -std=c++23 -shared -O3 \
  --export=exercise tests/android-cxx.cpp -o build/libexercise.so
nm -D --defined-only build/libexercise.so
```

Exports must be `extern "C"` and explicitly `noexcept`. Use register-sized
arithmetic values and pointers to plain caller-owned storage. Keep classes,
function pointers, ownership and exceptions inside the module. User imports,
host callbacks, user TLS and dynamic global initialization are unsupported.
Do not unload a module that owns runtime or static state.

Hypercc uses Bionic allocation, compiler-rt emulated TLS and its own C++
runtime. Host threads can enter concurrently. Mutexes and shared ownership
use synchronization from the first call. Thread creation belongs to the host.
Catch exceptions inside the module and report errors in the return value.
**An exception escaping a noexcept export calls abort directly.** A custom
`std::set_terminate` handler will not run on this path.

[The C++ test](../tests/android-cxx.sh) uses the NDK's API 29 static Bionic
startup objects for ARM64 TLS alignment. It runs both optimization levels
on x86-64 Linux and under AArch64 QEMU user mode, including four pthreads,
typed catches, object cleanup, memory alignment and expected SIGABRT exits.
Check dynamic loading and JNI separately on Android.

## Upstream compiler bootstrap

With an installed `ftlc` on x86-64 Linux, from the release's top directory (on another machine see
[other targets](#other-targets)):

```sh
flags="-std=c++23 -O3 -Wall -Wextra -Wno-unused-parameter"
mkdir -p build/gen
ftlc -std=c++23 -O3 src/tools/mkembed.cpp -o build/mkembed && build/mkembed src build/gen
ftlc -std=c++23 -O3 -Isrc -Ibuild/gen src/tools/mkimage.cpp -o build/mkimage
build/mkimage build/gen/libimage.bin build/gen/libimage_embed.cpp
ftlc $flags -Isrc -Ibuild/gen src/unity.cpp -static -o build/stage1
```

`build/stage1` is a working compiler. The published binary also carries a cache of precompiled runtime code,
recorded by compiling the programs in `src/tools/train`, and is built twice:

```sh
top=$PWD; mkdir -p build/rtmemo && n=0
for f in src/tools/train/*.c src/tools/train/*.cpp; do for o in -O0 -O3; do n=$((n+1)); mkdir -p build/rtmemo/$n
  (cd build/rtmemo && FTLC_RTMEMO_RECORD="$PWD/$n" FTLC_NOCACHE=1 "$top/build/stage1" $o "$top/$f" -o /dev/null); done; done
build/mkembed --rtmemo build/rtmemo build/gen
memo=-DFTLC_RTMEMO_IMAGE=$(sha256sum build/gen/rtmemo.inc | cut -c1-64)
build/stage1 $flags $memo -Isrc -Ibuild/gen src/unity.cpp -static -o build/stage2
build/stage2 $flags $memo -Isrc -Ibuild/gen src/unity.cpp -static -o build/stage3 && cmp build/stage2 build/stage3
```

Use `build/stage2` as `hypercc`. The upstream checksums apply only to unmodified seed binaries. Without an `ftlc`, build the first
compiler with GCC 14 or later: `g++ -std=c++23 -O0 -w -Isrc -Ibuild/gen src/unity.cpp -static -o build/stage0`
(and `mkembed`, `mkimage` with g++ the same way), then use `build/stage0` for stage 1.

## Other targets

Targets: `x64-linux`, `a64-linux`, `a64-macos`, `x64-windows`, `wasm64-wasi`, `wasm32-wasi`. For example
`a64-linux`:

```sh
defines="-DFTL_ARCH_A64 -DFTL_OS_LINUX"; target=a64-linux; gen=build/gen/$target
build/mkembed src $gen $target
build/stage2 -std=c++23 -O3 $defines -Isrc -I$gen src/tools/mkimage.cpp -o build/mkimage-$target
build/mkimage-$target $gen/libimage.bin $gen/libimage_embed.cpp
build/stage2 $flags $defines -Isrc -I$gen src/unity.cpp -static -o build/cross-$target   # a cross compiler
mkdir -p build/$target
build/cross-$target $flags $defines -fsigned-char -Isrc -I$gen src/unity.cpp -o build/$target/hypercc   # runs there
```

On an arm64 machine, build for that target from the start: use the installed `ftlc` in place of `build/stage2`, and the
last command is not needed: `build/cross-$target` runs there. On arm64 Linux give `-fsigned-char` to every one of these
commands, also to the one that builds `mkembed`; on macOS leave out `-static`.

Use `-fsigned-char` on arm64 Linux. For macOS, use `target=a64-macos` with
`-DFTL_ARCH_A64 -DFTL_OS_MACOS` and omit `-fsigned-char`. The other cross compilers take
`-DFTL_ARCH_X64 -DFTL_OS_WINDOWS` (`x64-windows`), `-DFTL_ARCH_WASM64 -DFTL_OS_WASI` (`wasm64-wasi`) and
`-DFTL_ARCH_WASM32 -DFTL_OS_WASI` (`wasm32-wasi`).
