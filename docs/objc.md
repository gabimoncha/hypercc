# Objective-C objects

On Apple silicon, `.m` and `.mm` files compile to native Mach-O objects that
follow the platform ABI. Link them with Apple's linker, next to Clang objects.

```bash
sdk=$(xcrun --sdk iphonesimulator --show-sdk-path)
hypercc --emit-macho=arm64-ios-simulator -isysroot "$sdk" -fobjc-arc -O3 View.m -o View.o
```

Use `arm64-macos`, `arm64-ios-simulator` or `arm64-ios`. `-F` adds a framework
directory. An object exports its external C definitions and classes.
Reserve `--export-all-c` for plain C input.
Objective-C and Objective-C++ keep Darwin compact unwind records even
with `-fno-unwind-tables`. They use the same [stack protection defaults
and flags](macho.md#native-frames-and-stack-protection) as other Apple
arm64 objects.

With the bundled library, Objective-C++ supports direct Itanium calls with up to eight arguments
including the receiver. Parameters can be numbers, enums or plain pointers to
named Objective-C classes. Results can be numbers, enums, object pointers or void.
Imports also support const lvalue references to simple numeric records and
nonvirtual const methods. A static accessor can return a reference to its
own class. Keep noncopyable host singletons opaque, including their size,
alignment and private fields.

An external free function taking just a `std::function<void()>` by value
and returning void can be called with a `void (^)(void)` block. In that case
compile [objc_function.cpp](../src/os/macos/objc_function.cpp) once with
Apple Clang++ for the target and link it with the program. The adapter lets
the host's libc++ copy the block and own the callback. A bundled
`std::function` cannot be passed directly. Exceptions must stay inside the
host function.

## Objective-C++ with SDK libc++

When C++ values cross the boundary with Clang, compile the `.mm` file with
the target SDK's libc++ and the [native C++ ABI](macho.md#native-c-objects).

```bash
sdk=$(xcrun --sdk iphonesimulator --show-sdk-path)
hypercc --emit-macho=arm64-ios-simulator --abi=itanium -c -stdlib=libc++ \
  -isysroot "$sdk" -std=c++20 -fobjc-arc -O3 Owner.mm -o Owner.o
```

Use the same SDK and target for the Clang peer. Link with Apple Clang++
and the frameworks the file uses. The SDK supplies the library headers,
and the host supplies libc++ and its allocation operators. This mode
supports C++ exports, virtual dispatch, and fixed message arguments such
as `std::shared_ptr<void>` by value. The caller constructs and destroys
the parameter. A method can move it into a C++ instance variable. A block
can also capture an SDK `std::function<void()>` directly.

An ordinary C++ `try` block in this mode can catch exceptions from a Clang
peer with `catch (std::exception&)`, `catch (const std::exception&)` and
`catch (...)`. These handlers can surround an Objective-C `@try`.
Typed Objective-C handlers leave C++ exceptions for the enclosing scope.
A catch-all can catch either.
Use `std::rethrow_if_nested` to inspect a nested exception from the peer.
By default the SDK headers use their exceptions-disabled configuration,
so calling an empty `std::function` terminates. Add `-fexceptions` to enable
the [native C++ throw subset](macho.md#native-c-exceptions), including direct
throws of `int` and selected SDK libc++ exceptions. C++ rethrows, other
C++ catch types and function try blocks remain unsupported.

Passing a C++ record with
strong ARC fields by value across this boundary is unsupported. A message
send cannot receive a nontrivial C++ result. Coroutines require the bundled
library. An unused inline definition can mention mutable shared storage.
Using that storage from an emitted function or table is still an error.

`bash tests/objc-itanium.sh HYPERCC` checks ownership in both directions,
escaping blocks, C++ symbols and virtual destruction against a Clang peer
on Apple silicon macOS.
`bash tests/objc-mixed-exceptions.sh HYPERCC` checks mixed handlers, ARC
and stack cleanup against a Clang peer at both optimization levels.
`bash tests/itanium-boundaries.sh HYPERCC` also tests explicit
`-fexceptions` with C++ and Objective-C++ peers.

## Objective-C language and runtime

Supported: messages, `super`, literals, subscripts, `@selector`, `@encode`,
`@available`, fast enumeration, `@autoreleasepool`, `@synchronized`,
class and category implementations, protocols, properties with synthesized
accessors, bit-field and C++ instance variables, and `+load`. Blocks can be
stored, copied and passed on, capture objects and C++ values, and share
`__block` variables. `-fobjc-arc` adds strong, weak, unretained and
autoreleasing variables, bridging casts and write-back of out parameters.

Native `@try`, `@catch`, `@finally`, `@throw object;` and `@throw;` use
Darwin compact unwind records and the Objective-C runtime personality.
Catch `NSException *`, `id` or `...`, in that order. A bare throw rethrows
the current exception. Returning from a try or catch runs its finally.
An exception leaving `@synchronized` releases the lock in either language.
Objective-C++ also unwinds live local objects in user functions without an
explicit handler. If construction throws, it destroys completed bases,
members and array elements in reverse order. A failed `new` expression
calls the matching deallocator when available.
An exception escaping a `noexcept` function terminates
the process. In plain Objective-C, use a protected scope when an exceptional
exit requires local cleanup.

Under ARC, C++ classes and lambda captures can own strong object pointers.
The compiler retains on copy, clears moved fields and releases on destruction.
Use `T *__strong &` to mutate a caller's strong object pointer. An unqualified
`T *&` parameter defaults to `__autoreleasing`. The two ownership modes
cannot share a mutable reference. Run `bash tests/objc-arc-references.sh HYPERCC`
to check slot identity and forwarding with both C++ libraries and Apple Clang.
Direct `std::exchange` calls on strong object slots transfer the old reference
to the result and copy or move the replacement. Taking the address of this
specialization is unsupported. In `@try`, temporary object and block cleanup
runs only after initialization succeeds, including on repeated loop iterations.
In Objective-C, a flat C struct made entirely of strong object pointers can
be initialized, copied, captured by a block, returned by a method or passed
and returned by value across a Clang C function boundary.

With the bundled library, a `.mm` file that uses C++ containers, strings, clocks
or function-local statics also needs `src/os/macos/closed.cpp`, built with Clang
and linked once per program.
Bundled container failures such as an oversized `vector::resize` terminate
the process. Objective-C++ objects cannot use the private C++ exception
runtime or user-defined thread-local storage.

The logging builtins support a single C string with `%s`, `%{public}s` or
`%{private}s`. The compiler emits the format in `__TEXT,__oslogstring`.
The runtime uses the platform's C++ demangler. Availability checks use
the iOS base platform on Simulator. Later SDK introductions and explicit
weak imports can remain unresolved on older systems.
Availability attributes supplied only through pragma regions such as
`API_AVAILABLE_BEGIN` do not yet mark imports weak. Verify minimum-OS
support for those imports separately.

Each of these stops with an error:

- Other catch types, C++ handlers outside SDK Objective-C++ mode, and returning,
  jumping out of or defining labels in a finally. To rethrow inside a
  finally, use a catch declared inside that finally.
- Under ARC, weak fields or weak by-value lambda captures, union members and
  arrays of object pointers, direct object elements in C++ library containers,
  and static arrays with nonconstant object initializers.
- C structs with strong fields in nested records, arrays, instance variables,
  `__block` storage, message arguments or variadic arguments.
- Passing a bundled class with a nontrivial copy, such as `std::string`, by
  value in a message. Its layout differs from SDK libc++.
- A native call that returns a small struct and also passes arguments on the
  stack.
- Without ARC, returning a block that is still on the stack, and capturing a
  C++ object in a block.

`bash tests/objc-exceptions.sh HYPERCC` checks native exceptions under
Foundation with and without ARC in both languages.
`bash tests/objc-unwind.sh HYPERCC` checks cross-thread lock acquisition,
C++ destruction and termination at a `noexcept` boundary.
`bash tests/objc-ctor-unwind.sh HYPERCC` checks partial construction, ARC
field cleanup and deallocation with both C++ libraries and Apple Clang.
`bash tests/objc-classes.sh HYPERCC` runs the programs in `tests/objc` under
Foundation and compares the runtime metadata with Clang's. `macho-blocks.sh` and
`macho-blocks-arc.sh` check blocks against Clang and the system blocks runtime.
