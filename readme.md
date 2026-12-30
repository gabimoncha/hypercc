# hypercc

hypercc is an experimental fork of Rysana's FTLC 0.5.6, a C23 and C++23 compiler with its own runtime and library.
The experimental library targets produce [native arm64 Mach-O objects](docs/macho.md)
and [Android ELF shared libraries](docs/build.md#android-shared-libraries).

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

## More

- Docs: [start here](docs/start-here.md)
- [Command line](docs/command-line.md)
- [Targets](docs/targets.md)

## License

MIT, with a runtime exception: programs you compile with FTLC are yours. A few math routines are from LLVM and
Arm, under Apache 2.0 with LLVM exceptions ([LICENSE](LICENSE)).

FTLC and its logo are trademarks of Rysana, Inc.; please give a modified version a different name.
