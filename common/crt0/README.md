# Limited C runtime

This directory contains some limited C runtime features. It will take care of booting the binary, setting up some minimal environment and then call the main function. It also contains some basic implementations of standard C functions which are required by the compiler when doing self-hosted compilation.

## Using very bare C runtime
The file `crt0.s` is the entry point of the C runtime. It enables the GTE (COP2), widens expansion region 2 (DEV8, at `0x1f802000`) to at least 256 bytes, where the BIOS leaves it at 128, clears the BSS section, and calls the `main` function. It does not run C++ constructors.

## Using C++ runtime
The file `crt0cxx.s` is the entry point of the C++ runtime. It does the same setup as `crt0.s`, and then goes to the `cxxglue.c` file, which runs the constructors and calls the `main` function. The `cxxglue.c` file also contains the minimal implementation of the C++ runtime that is required by the C++ compiler.

## Stack and global pointer
Neither entry point sets `$sp` or `$gp`: a program runs on the stack its loader gives it. The BIOS takes `$sp` from the header of a PS-X EXE, which `ps-exe.ld` fills in with 256 bytes below the end of RAM, or with the `_sp` symbol if there is one. A CPE carries no stack address, so whatever loads one has to have `$sp` in a sensible place. nugget code is compiled not to need `$gp`.

## Command-line arguments
Both entry points call `main` with an argc of 1 and an argv of `{"PSX.EXE"}`. Add `common/crt0/args.c` to `SRCS` to get them from the PCDRV host instead, as described in [PCDRV.md](https://github.com/ps1dev/standards/blob/main/PCDRV.md): PCSX-Redux's `-guestarg`, or psxmon's `--guest-arg`. Without a host, or without arguments, the values above stay. The programs in `tests` and the ones built with `psyqo/snitch.mk` have it already. It is not on by default for anything else, because it issues a `break` before `main`, and a program meant for release should not depend on what a cartridge or a debugger does with one.

## Memory C runtime functions
The files `memory-c.c` and `memory-s.s` contain the 4 basic memory functions that are required by the self-hosted C and C++ compilers. These are `memcpy`, `memset`, `memcmp`, and `memmove`. These are implemented in a very basic way, being very small, and are not optimized for speed. They also contain optimized versions of `memcpy` and `memset` for the MIPS architecture, available using the LDFLAGS `-Wl,-wrap,memcpy` and `-Wl,-wrap,memset` toggles. They are somewhat bigger, but much faster. Their unroll and batch depths are set by the hardware measurements in `tests/libc/memops-unroll`, which is also where to re-check them if either is changed. Note that these 4 functions are available directly when writing C or C++ code using the `__builtin_memcpy`, `__builtin_memset`, `__builtin_memcmp` and `__builtin_memmove` functions, with no need to include any header file.
