# Clarus: rules for working in this repository

Clarus runs hosted (Linux, Windows), in UEFI firmware (speech.efi) and inside the Linux kernel, as
two kernel modules built from `zig build kernel-src`: `clarus_selftest.ko`
(`port/linux-kernel/selftest`) and the Speakup synthesizer `speakup_clarus.ko`
(`port/linux-kernel/speakup`). Every change to the engine or a language must keep all of them
building and giving the same samples.

## Fixed point only, in everything that ships

Code compiled into the library or the modules (`src/`, `lang/`, `include/`, `port/`) has no
floating point at all: no `float` or `double` types, literals, casts or constants, and no
`<math.h>`. The kernel and UEFI builds have no floating point unit to use and no libm, and fixed
point gives the same integers on every target.

- Compute with `src/base/fxmath.h`: `clarus_q` (Q32.32) and its exp, exp2, ln, log2, log10, pow,
  sqrt, sin/cos, sinpi/cospi, tanh, floor, ceil and rounding. `src/base/fixed.h` has the exact
  128-bit arithmetic and the precise kernels underneath. If a function is missing, add it there,
  with a test in `tests/unit/t_base_fxmath.c` against libm.
- Write constants as integer ratios, `CLARUS_Q(85, 100)` for 0.85, or as integer tables in
  tenths or hundredths.
- When a value is a ratio of integers (durations, counts), keep it an exact fraction and round
  once (`clarus_q_ratio(a * n, d)`). Rounding a ratio to 2^-32 first moves exact halves to one
  side; the result then differs from what the code means.
- When converting floating-point code (an upstream model, for example), compare its output with
  the floating-point original: `clarus-stage --emit L3=...` (the plan) should match exactly, and
  `--emit L6=...` (the frames) to within a unit or so.
- Host tools (`tools/`) and tests (`tests/`) may use libm. Nothing they compute may reach the
  library except as generated tables, which the generators check (`tools/gen/README`).

## The kernel's other constraints

- No stack frame reaches 1024 bytes (2048 under KASAN): Kbuild refuses it
  (`-Wframe-larger-than`). Large temporaries go on the scratch stack (`src/base/scratch.h`) or the
  arena. No recursion that deepens with the input, and no variable-length arrays.
- That holds after inlining too. Kernels built with Clang and LTO (CachyOS's) merge callees into
  their callers at link time, which only `ld.lld` reports, as a warning `-Werror` does not catch:
  build against such a kernel with `LLVM=1` and read the link output.
- Only the C library surface in `port/linux-kernel/include` exists there. A libc function it
  lacks is replaced by the kernel's recommended equivalent under `#ifdef __KERNEL__` (`strncpy`
  is `strscpy_pad`); never by a reimplementation or a hack. Use the kernel's own headers; never
  vendor copies of them (Speakup's come from the kernel tree, or kernel.org for that release).
- Static state that lives for the process (caches of opened language data, unpacked packs) must
  be released by `clarus_core_release()` (`src/engine/engine.h`). The modules call it as they
  unload; anything it misses is a leak kmemleak reports, or a dangling cache on reload.
- Kernel-version differences in `port/linux-kernel` are `LINUX_VERSION_CODE` tests. Linux 5.10
  and later, on every little-endian architecture, 32-bit and 64-bit (packs are little-endian;
  `src/base/base.h` asserts it).
- No `/` or `%` on a 64-bit operand (but by a constant power of two): a 32-bit kernel has no
  `__divdi3` for the compiler to call. Write `clarus_udiv64`, `clarus_umod64`, `clarus_sdiv64`
  or `clarus_smod64` (`src/base/base.h`), which are `linux/math64.h`'s division in the kernel.

## Everything new must reach the kernel export

`build.zig`'s `addKernelSource` lists the export's sources itself; it does not use
`coreModule`. A new source directory, a language's model directory (as `lang/plpl/model`) or a
build define (as `CLARUS_POLISH`) added to `coreModule` must be added there too. Otherwise the
kernel build silently lacks it and speaks differently from the hosted library.

## Checking a change

- `zig build test`: the unit tests, the vectors and selfhash.
- `zig build kernel-src`, then `make -C zig-out/kernel-src KDIR=<kernel build dir> KCFLAGS=-Werror`
  builds both modules. Both `.ko` files must come out: `speakup_clarus.ko` is skipped, with only
  a warning, when Speakup's headers cannot be found. Build against a 32-bit kernel too (i386 or
  arm, `ARCH=... LLVM=1`): a 64-bit division left as an operator is an undefined `__divdi3` or
  `__aeabi_ldivmod` there, which modpost refuses.
- `port/linux-kernel/tests` boots them in QEMU (`tests/README`). The self-test's hashes must
  equal the hosted library's (`tests/expected-selftest.txt`, from `clarus-stage -L TAG -w`).
  Update that file only for an intended change of output. `run-matrix.sh` runs every scenario on
  a list of kernels; the torture scenario on a KASAN kernel is the strictest check.
