# Start here

[Build the compiler](install.md) and put its directory on your command search path for these examples.

## First compile

```
$ cat hello.c
#include <stdio.h>
int main(void) { printf("hello\n"); }
$ hypercc hello.c
$ ./a.out
hello
```

C++ is the same: `hypercc -o app main.cpp util.cpp`.

## Run a file directly

```sh
hypercc run prog.c arg1 arg2
```

This compiles and runs it; an unchanged file is not compiled again. A file whose first line is
`#!/usr/bin/env -S hypercc run` runs as a script.

## Four things to know

- `hypercc` optimizes by default (as `-O3`). Use `-O0` (or `-g` alone) for a debug build.
- The output is a static executable with hypercc's C and C++ libraries built in. hypercc does not link prebuilt
  libraries: compile a dependency from its sources on the same command line (`-lm` and `-lpthread` need nothing).
- On x86-64 the programs it builds target Haswell (2013) by default: add `-march=x86-64` to run them on any
  x86-64 CPU.
- hypercc can be extended: a [plugin](plugins.md) turns a data file, a query or a small language into C++ while
  your program builds. Worth knowing before you pick libraries.

## Next

- [Native Mach-O objects for iOS, Simulator and macOS](macho.md)

- [Command line](command-line.md)
- [How hypercc differs from GCC and Clang](differences.md): read before porting a project.
- [Diagnostics, warnings and fixes](diagnostics.md)
- [Library additions](library.md): hypercc's own headers and names, beyond the standard.
- [Shared libraries](shared-libraries.md): `dlopen` (experimental).
- [Targets](targets.md), [plugins](plugins.md), [install from source](install.md), [build from source](build.md)
- [For coding agents](agents.md), [changes](changes/)
