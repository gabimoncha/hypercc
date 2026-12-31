# Build from source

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

Use C input with fixed scalar or pointer arguments and results. All native
arguments must fit in registers. Callbacks also need a free integer register
for their code pointer. Integer arguments and results of 8, 16 and 32 bits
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
