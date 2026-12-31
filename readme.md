# hypercc

hypercc is an experimental fork of Rysana's FTLC 0.5.10, a C23 and C++23 compiler with its own runtime and library.
The experimental library targets produce [native arm64 Mach-O objects](docs/macho.md)
and [Android ELF shared libraries](docs/build.md#android-shared-libraries).
Android's opt-in [isolated C++ mode](docs/build.md#isolated-android-c)
keeps exceptions and C++ objects private behind flat C exports.

- Rysana reports testing upstream FTLC against GCC and Clang on tens of millions of programs and real-world projects.
  The fork has separate, narrower test coverage.
- Upstream targets include x86-64 Linux, arm64 Linux, macOS, Windows and WebAssembly (WASI).
  Apple silicon and the new iOS object mode are experimental.
- Optimizes by default and compiles on all cores, direct to machine code.
- Clear diagnostics with auto-fixes, built-in lints, and JSON form for tools.
- Make it your own: [plugins](docs/plugins.md) run your code inside the compiler, at native speed. A query, a
  grammar, a schema or a script becomes checked C++ before the optimizer sees it, so it costs nothing at run time.

## Build

[Build hypercc from source](docs/install.md). The release checksums refer to the upstream bootstrap compiler.

## Closed C++ modules on Apple silicon

Use [`--macho-cxx --macho-closed`](docs/macho.md#closed-c-modules) with
`--emit-macho=arm64-macos`, `arm64-ios-simulator` or `arm64-ios` to compile
all sources together behind named C exports. This experimental mode runs
unmodified Yoga layout code using its no-exceptions path. The module owns
its C++ types, function IDs and static data. Link the small
[Apple Clang adapter](src/os/macos/closed.cpp) once with the host.

By default, serialize host calls and use the non-throwing implementation.
Add [`--macho-exceptions`](docs/macho.md#private-exceptions) for private
throws and catches behind `extern "C"` `noexcept` exports. Exception state
is isolated by module and thread. Both modes reject user imports, pointer
results and user TLS. Keep the default freestanding mode for modules that
call host imports. Run `bash tests/macho-closed.sh build/hypercc` and
`bash tests/macho-exceptions.sh build/hypercc` on Apple silicon.

## More

- Docs: [start here](docs/start-here.md)
- [Command line](docs/command-line.md)
- [Targets](docs/targets.md)

## License

MIT, with a runtime exception: programs you compile with FTLC are yours. A few math routines are from LLVM and
Arm, under Apache 2.0 with LLVM exceptions ([LICENSE](LICENSE)).

FTLC and its logo are trademarks of Rysana, Inc.; please give a modified version a different name.
