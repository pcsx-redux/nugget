# isc-bus results

SCPH-1000, SCPH-1001, SCPH-5501, SCPH-7001 and SCPH-9002. Addresses:
1F801404h (I/O gap), 1F800414h (past the scratchpad), 20000428h, C000043Ch,
00800440h (past the 8MB RAM window), 1F000454h (EXP1, loads only),
FFFE0464h (loads only), and RAM through KSEG0 (80014470h) and KUSEG
(00014478h) for comparison.

With IsC clear, every non-RAM address except EXP1 raises DBE (Cause
0000001Ch), loads and stores alike (FFFE0464h was only loaded), with EPC on
the instruction after the access. The RAM addresses are not run with IsC clear.
BadVaddr is not written. EXP1 reads 0 on four consoles and FFFFFFFFh on the
SCPH-9002, with no exception.

With IsC set no access raises an exception, under 0001E988h, 0001E98Ch,
0001E908h or 0001E188h (IS1 clear), on any console. Only address bits 11-2
pick the i-cache word; the rest are ignored:

| BCC | stores | loads |
|---|---|---|
| 0001E988h | code word at bits 11-2 written | code word at bits 11-2 |
| 0001E98Ch | tag of line bits 11-4 written, valid from the data, no match after | that line's tag, match bit clear |
| 0001E908h | code word at bits 11-2 written | code word at bits 11-2 |
| 0001E188h | i-cache untouched | the value an earlier 0001E988h store to the same address wrote |

Sub-word stores write the whole register: under 0001E988h, sh and sb to RAM
through KSEG0 and KUSEG replace all four bytes of the code word, and no other
word or tag changes, on all five consoles. Under 0001E188h the two addresses
nothing stored to (1F000454h, FFFE0464h) read different values on each
console. Under 0001E988h, SCPH-7001 and SCPH-9002 loads do not return the
code word as is (see spad-isc/RESULTS.md); the other three consoles do.
