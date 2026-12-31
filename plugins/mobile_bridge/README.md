# Mobile bridge

The mobile plugin reads a single C++ translation unit. It checks each
`[[mobile::export]]` declaration as the parser reaches it and emits matching
bindings from the typed program at link time. The second compile puts
the generated definitions next to the original C++ types. The mobile app
links the resulting object. It never loads a compiler plugin.

## Build and test

Start at the repository root. Follow [the host build](../../docs/build.md)
through generation of the library image. Add
`-DFTLC_PLUGINS -Iplugins/mobile_bridge` to the host unity build, keeping
the target defines and generated include directory. Name the executable
`hypercc-mobile`. This selects only the mobile plugin. For a combined
build, add `#include "mobile_bridge/mobile.cpp"` to the plugin list
described in [the plugin guide](../../docs/plugins.md).

```bash
set -euo pipefail
cc=$PWD/hypercc-mobile
bash tests/mobile-bridge.sh "$cc"
out=$(mktemp -d)
src=plugins/mobile_bridge/example.cpp
{ cat "$src"; echo; echo 'int main() { return 0; }'; } > "$out/discover.cpp"
"$cc" -std=c++23 --plugin-out="$out/gen" "$out/discover.cpp" -o "$out/discover"
cat "$src" "$out/gen/MobileBridge.inc" > "$out/library.cpp"
```

The discovery entry point is only for the host link. Always regenerate in
a fresh directory after changing inputs. Use identical types and macros at
both stages. The example uses a single header-free source file.

On Apple silicon, build the Simulator object and pass
`-import-objc-header "$out/gen/MobileBridge.h"` to Swift when compiling
`MobileBridge.swift` together with the application.

```bash
"$cc" --emit-macho=arm64-ios-simulator --macho-cxx -DMOBILE_MACHO \
    -std=c++23 -O3 "$out/library.cpp" -o "$out/library.o"
```

On Linux, use the matching Android cross driver for each ABI. The generated
export list contains one driver argument per line. Compile the JNI file as C
with NDK Clang, link it with the object into a shared library and load that
library before calling the Kotlin object `org.hypercc.bridge.MobileBridge`.
Keep its package, class and method names intact when shrinking.

```bash
mapfile -t exports < "$out/gen/android.exports"
"$ANDROID_CC" --android-cxx --android-object -std=c++23 -O3 "${exports[@]}" \
    "$out/library.cpp" -o "$out/library.o"
"$NDK_CLANG" -fPIC -shared "$out/gen/MobileBridge.c" "$out/library.o" -o "$out/libbridge.so"
```

## Contract

Use unique global names made of ASCII letters and digits, with distinct
names after capitalizing the first letter. The supported functions have
a definition, a `noexcept` contract, a numeric result and up to six
arguments. Values are signed 32-bit `int`, `float` or `double`. Avoid
overloads, templates, immediate functions and default arguments.
Variadic functions are rejected. A marked
aggregate struct takes its fields in declaration order and supplies a
single `invoke() const noexcept` method without volatile or reference
qualifiers. Keep fields public. The plugin view reports member access
for fields and functions only. Compile the generated shim to complete
validation of the selected call. For example,
`MobileBridge.callLayout(101, 9)` constructs a temporary `Layout`
inside the module and returns 83. No struct layout crosses the boundary.

For a host executable calling a dynamically loaded library, include
`MobileCallbacks.inc` after the shim. The generated `callback_addRow()`
converts the function to a native callback for a library's function table.
The host regression passes that table to an independently compiled C
library. On mobile, use the address of the exported C symbol in native
code. The closed mobile runtime does not provide the executable loader's
callback conversion machinery. Swift closures and JVM objects stay on the
platform side.
