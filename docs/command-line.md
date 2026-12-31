# Command line

```sh
hypercc [options] <file.c|file.cpp|file.o>...
hypercc run [options] <file> [args]...      # several files: hypercc run <files>... -- [args]...
hypercc help [<topic>]
```

Options follow GCC's spelling, so most build systems work with `CC=hypercc CXX=hypercc`. `hypercc help all` lists the main
ones.

## Output

```sh
hypercc -o app main.c util.c   # a static executable (default name: a.out)
hypercc -pie -o app main.c     # Linux: a static PIE, loaded at a random address
hypercc -fdlopen -o app main.c # Linux: a program that can open shared libraries (experimental)
hypercc -c util.c              # an object, for a later hypercc link only
hypercc -S main.c              # writes main.s, an assembly listing for reading (needs objdump)
hypercc -E main.c              # preprocess only
hypercc -MD -MF dep.d main.c   # make dependencies (also -MMD -MT -MP)
```

`-lm`, `-lpthread`, `-ldl`, `-lstdc++` need nothing; any other library: add its sources. `-ldl` alone does not
make `dlopen` work on Linux: that takes `-fdlopen` ([shared-libraries.md](shared-libraries.md)).

An object file (`-c`) and an archive of them hold the source text, absolute paths and the `-D` definitions:
treat them as source; only `hypercc` can link them. To share a program without its source, ship the linked executable.

On Apple silicon, use `hypercc --emit-macho=arm64-ios-simulator bridge.c -o bridge.o` for an Apple-linkable object. The other targets are `arm64-ios` and `arm64-macos`. Use a named C export and link the result in the host. See [native Mach-O objects](macho.md) for the ABI limits. This output mode cannot be combined with `-c`, `run` or `--diff-opt`.

## Speed

```sh
hypercc main.c                 # optimized: -O3 is the default
hypercc -O0 main.c             # no optimization; -g alone also picks -O0
hypercc -Os main.c             # smaller code
hypercc -j 8 main.c            # threads (default: one per core)
hypercc --cache main.c         # reuse unchanged compiles (FTLC_CACHE=1: always)
hypercc --pgo-train='{exe} input.txt' main.c   # profile-guided, in one step
hypercc --diff-opt main.c      # run at -O0 and -O3 and compare the output
hypercc --facts=facts.json main.c   # what the optimizer did, as JSON
```

On Linux, set `FTLC_CACHE=link` in a Make or Ninja build to cache the final compiler command while leaving
`-c` to the build system. On x86-64 the final command can reuse machine code for unchanged functions after
an edit. It still parses the program and checks headers. Explicit `--cache` and `--cache=off` override the
environment setting. Set `FTLC_CACHE_DIR` to a directory with trusted writers.
Set `FTLC_CACHE_VERIFY=full` to rebuild cache hits and compare the complete result.

On Linux, `FTLC_UNIT_JOBS=4 hypercc -j8 -c a.c b.c c.c d.c` compiles up to four of the sources at once (largest
first), each with its share of the threads (here two); `-fsyntax-only` too. The default is one source at a time.
Diagnostics show in the order the command names the sources, and the exit status is the worst. Each source
compiling at once takes its own memory. A command that writes other files (`-o` with `-c`, `-MD`, `--fix`,
`--plugin-out`), reads standard input or names one object twice (`a/x.c b/x.c`) compiles one source at a time.

`-g` adds debug information. On x86-64 Linux at `-O0`, gdb stops at a function or a `file:line`, `bt` shows
names and lines, and locals, arguments and class members print; library types such as `std::string` show their
raw fields.

`--facts=<file>` writes one JSON object, `{"ftlc_facts": 1, "opt": 3, "functions": [...]}`, with an entry for
each function in the program: its `name`, where it is defined (`at`, as `file:line`), its size before and after
optimization (`ir_before`, `ir_after`) and in machine code (`code_bytes`), the calls it inlined (`inlined`), the
calls left and why each was not inlined (`calls`, e.g. `"callee too large (76 > 60 IR instructions)"`), its loops
and whether each was vectorized, or why not (`loops`), and whether it may throw, allocate or make a system call
(`may_throw`, `allocates`, `syscall`: `null`, or the call or instruction that does). `runtime` is `true` for the
standard library's own functions. The program is the same as without `--facts`. The file is written at the link:
with `-c` there is nothing to write.

## Language and target

```sh
hypercc -std=c17 main.c                    # C standard (default gnu23)
hypercc -std=c++26 main.cpp                # C++ is C++23; c++26 adds contracts
hypercc -I inc -D NAME=1 main.c            # headers from inc; define NAME as 1
hypercc -march=x86-64 main.c               # any x86-64 CPU (default: haswell)
hypercc -fsanitize=undefined main.c        # check for undefined behavior at run time
```

## Warnings and diagnostics

```sh
hypercc -Wall -Wextra main.c       # more warnings
hypercc -Wno-sign-compare main.c   # one warning off, by the [-W...] name it prints
hypercc -Werror main.c             # warnings as errors
hypercc --fix main.c               # apply the suggested fixes, build nothing (--fix-dry-run: a diff)
hypercc --diagnostics-format=json main.c   # one JSON object per diagnostic
```

See [diagnostics](diagnostics.md).
