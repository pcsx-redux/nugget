# Vendored third party code

Code copied into the tree rather than pulled as a submodule, with where it came from, the upstream
version it was taken from when that is known, and the local changes it carries, so each copy can
be compared against upstream and updated. An unknown base is found by diffing against upstream.

| Path | Upstream | Base | Local changes |
|---|---|---|---|
| `third_party/EASTL` | https://github.com/electronicarts/EASTL | 3.18.00 | one float fix in `source/hashtable.cpp` |
| `third_party/EABase` | https://github.com/electronicarts/EABase | 2.09.12 | none |
| `third_party/snitch` | https://github.com/snitch-org/snitch | 1.4.0 | skip message escaped in the Catch2 XML reporter, room for 512 test cases |
| `third_party/arith64` | https://github.com/glitchub/arith64 | unknown | none |
| `common/libc/xprintf.c`, `xprintf.h` | D. Richard Hipp's xprintf, by way of uC-sdk | CVS revision 1.1 (1998) | vsnprintf with no room measures through a null output |
