# arm64 Linux

Experimental: a cross compiler, and a compiler that runs on arm64 Linux itself.

- [Build hypercc from source](../install.md).
- Output: a static ELF executable; with `-pie` a static PIE, loaded at a random address; with `-fdlopen`
  (experimental) one that can open [shared libraries](../shared-libraries.md).
- `hypercc` and the programs it builds run on every ARMv8.0 CPU, Cortex-A53, A57 and A72 (Raspberry Pi 3 and 4)
  included: each atomic operation uses LSE where the CPU has it, else an LL/SC loop. `-march=armv8.1-a` (or newer, or
  `+lse`) leaves out the check and the loop.
- `long double` has `double`'s precision in 16 bytes, not the 128-bit format GCC uses on arm64 Linux.
- Integer and float loops and GNU vector types use NEON, as does straight-line code on 4 x 32 bits or 2 doubles; `<arm_neon.h>` provides a scalar-backed f32/f64 subset (`vld1q`, `vst1q`, `vceqq`, `vandq`, `vminvq`, `vreinterpretq`, `vmulq_laneq`, `vfmaq_laneq`).
- Use `float` and `double` for scalar NEON operands in C++. The global `float32_t` and `float64_t` aliases are C-only to preserve the standard library's distinct extended floating-point types.
- Inline asm is limited to barriers and hints (`dmb`, `dsb`, `isb`, `yield`, `wfe`, `sev`, `nop`, `brk`), reads of the
  timer and identification registers (`mrs %0, cntvct_el0` ...) and `mrs`/`msr` of `fpcr` and `fpsr`; no x86 intrinsics.
- `-g` writes the symbol table and the types, but no function or line information yet.
- Optimized code keeps no frame-pointer chain, as on x86-64: `-fno-omit-frame-pointer`, `-g` and `-O0` keep one (x29), for
  profilers and debuggers that walk it.
- Plain `char` is unsigned, as with GCC.
