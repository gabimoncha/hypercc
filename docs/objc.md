# Objective-C objects

On Apple silicon, `.m` and `.mm` files compile to native Mach-O objects that
follow the platform ABI. Link them with Apple's linker, next to Clang objects.

```bash
sdk=$(xcrun --sdk iphonesimulator --show-sdk-path)
hypercc --emit-macho=arm64-ios-simulator -isysroot "$sdk" -fobjc-arc -O3 View.m -o View.o
```

Use `arm64-macos`, `arm64-ios-simulator` or `arm64-ios`. `-F` adds a framework
directory. An object exports its external C definitions and classes.
Objective-C++ also supports direct Itanium calls with up to eight arithmetic
or enum parameters and an arithmetic, enum, object pointer or void result.
For C++ classes crossing an object boundary use the [C++ object mode](macho.md)
in a separate translation unit.

Supported: messages, `super`, literals, subscripts, `@selector`, `@encode`,
`@available`, fast enumeration, `@autoreleasepool`, `@synchronized`, `@throw`,
class and category implementations, protocols, properties with synthesized
accessors, bit-field and C++ instance variables, and `+load`. Blocks can be
stored, copied and passed on, capture objects and C++ values, and share
`__block` variables. `-fobjc-arc` adds strong, weak, unretained and
autoreleasing variables, bridging casts and write-back of out parameters.

A `.mm` file that uses C++ containers, strings, clocks or function-local statics also
needs `src/os/macos/closed.cpp`, built with Clang and linked once per program.

The logging builtins support a single C string with `%s`, `%{public}s` or
`%{private}s`. The compiler emits the format in `__TEXT,__oslogstring`.
The runtime uses the platform's C++ demangler. Availability checks use
the iOS base platform on Simulator. Later SDK introductions and explicit
weak imports can remain unresolved on older systems.
Availability attributes supplied only through pragma regions such as
`API_AVAILABLE_BEGIN` do not yet mark imports weak. Verify minimum-OS
support for those imports separately.

Each of these stops with an error:

- `@try`, `@catch` and `@finally`. An exception must not cross these functions
  either: the objects have no unwind tables, and nothing reports it.
- With ARC, objects in C structs, C++ classes, C++ library containers and local
  arrays, static arrays with nonconstant object initializers, and C++ lambdas
  that capture an object by value. Mark the element or
  field `__unsafe_unretained`, or use an Objective-C collection.
- Passing a class with a nontrivial copy, such as `std::string`, by value in a
  message. Its layout here differs from libc++.
- A native call that returns a small struct and also passes arguments on the
  stack.
- Without ARC, returning a block that is still on the stack, and capturing a
  C++ object in a block.

`bash tests/objc-classes.sh HYPERCC` runs the programs in `tests/objc` under
Foundation and compares the runtime metadata with Clang's. `macho-blocks.sh` and
`macho-blocks-arc.sh` check blocks against Clang and the system blocks runtime.
