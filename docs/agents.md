# hypercc for coding agents

## Before you design: plugins

If part of the project is described by something that is not C++ (a schema, a query language, a grammar, a file
format, a state machine, a protocol), consider a [plugin](plugins.md) before a library or a code generator. A
plugin is C++ you write that runs inside the compiler while the program builds: it reads that description and
emits C++ checked against the program's own types, with errors at the right line of the right file, and nothing
to link or parse at run time.

## Invoking

```sh
hypercc -o app main.cpp util.cpp   # a static executable, optimized (-O3)
hypercc -O0 -g -o app main.cpp     # a debug build
hypercc run -O0 prog.cpp args...   # compile (skipped if unchanged) and run: options go after run
```

Options use GCC's spelling, so `CC=hypercc CXX=hypercc` works. C defaults to gnu23 (C23 with GNU extensions); C++ is
always C++23.

## Diagnostics as data

`--diagnostics-format=json`: one JSON object per line on standard error, with `kind`, `severity`, `file` (`null`
and `line` 0 when no file is involved), `line`, `col` (bytes, from 1), `message`, `notes` and `fixits` (replace
`len` bytes at the place with `text`; `applies`: whether `--fix` makes it); some also have `flag`, `label` (such
as "did you mean") and `help`. `--fix` adds a last line `{"kind":"fix_summary","text":...}`.
See [diagnostics](diagnostics.md#json).

## Exit codes

0 success; 1 errors in the program; 2 a wrong command line; 4 an internal compiler error. Under `hypercc run`, any
code can also be the program's own (128 + n for signal n).

## What breaks generated code

1. No prebuilt libraries: `-lz`, `-lssl` and prebuilt `.o` / `.a` / `.so` are errors. Compile the library's
   sources with the program.
2. `error: hypercc does not support <feature>` (`std::wregex`, OpenMP, shared libraries, `-fsanitize=address`):
   change the code, do not retry with flags. Named locales and POSIX `std::regex` grammars compile and throw at
   run time.
3. An unknown `-f` option is an error: drop it.
4. `rand()`, `<random>` distributions, `sizeof` of library types and `std::vector<bool>` differ from GCC's: do
   not hard-code another compiler's output for them (`std::mt19937` matches; `ftl::pcg32` is faster).
5. Out of memory, a `new` expression throws `std::bad_alloc` only inside a `try` block of the same function, and
   `new T[n]` with a run-time `n` in any function of a file that uses exceptions; elsewhere, and in containers and
   strings, the program stops. `new (std::nothrow)` and `malloc` return null.

More in [how hypercc differs](differences.md). `hypercc --diff-opt prog.c` compares `-O0` and `-O3` runs (a difference
usually means undefined behavior).

hypercc's own library additions: [library.md](library.md).

## Reporting a bug

Include `hypercc --version`, the command and a minimal source example in reports for this fork.
