# spad-isc results

SCPH-1000, SCPH-1001, SCPH-5501, SCPH-7001 and SCPH-9002, three passes each,
every pass the same. Before each arm the scratchpad word at 1F800000h holds a
seed and i-cache line 0 word 0 holds a different code word; `spad` is the
scratchpad word read normally afterwards, `code` the code word read in code
mode. 9F800000h gives the same results as 1F800000h.

| BCC | IsC | access at 1F800000h | scratchpad | i-cache |
|---|---|---|---|---|
| 0001E988h | 1 | sw/sh/sb | written, whole word | code word written, whole word |
| 0001E988h | 1 | lw/lh/lb | untouched | load returns the code word (see below) |
| 0001E98Ch | 1 | sw/sh/sb | untouched | tag written (valid 5h) |
| 0001E98Ch | 1 | lw/lh/lb | untouched | load returns the tag, 10000010h |
| 0001E90Ch | 1 | sw/sh/sb | untouched | tag written (valid 5h) |
| 0001E90Ch | 1 | lw | untouched | load returns 10000000h (lh/lb 0) |
| 0001E908h | 1 | sw/sh/sb | untouched | code word written, whole word |
| 0001E908h | 1 | lw/lh/lb | untouched | load returns the code word |
| 0001E988h, 0001E98Ch | 0 | sw / lw | written / read | untouched |
| 0001E90Ch, 0001E908h | 0 | sw | untouched | untouched |
| 0001E90Ch, 0001E908h | 0 | lw | console hangs | |

With IsC set, sh and sb write the whole register to both
the scratchpad and the code word. Loads from the same i-cache line through
RAM (80014000h) return the same values, except under 0001E90Ch, where they
return 10000010h.

Under 0001E988h with IsC set, SCPH-1000, SCPH-1001 and SCPH-5501 load the
code word. SCPH-7001 and SCPH-9002 load a value whose upper half is the code
word's and whose lower half is the code word ANDed with the scratchpad word
of the same index, on all 27 such loads in these runs, the RAM ones included.
The memory control registers (1F801000h-1F801020h) and RAM_SIZE (1F801060h)
are printed at start: the SCPH-7001 reads the same values as the SCPH-5501,
which loads the code word. Built with FORCE_MEMCTL set to the SCPH-1001's
values for 1F801000h-1F801020h (RAM_SIZE left at 00000B88h, since writing the
SCPH-1001's 00000B80h stopped the program on both), SCPH-7001 and SCPH-9002
still return the ANDed value.

The two DS-clear loads (arms 66 and 67) are skipped by default; build with
`make DEFINES=SKIP_ARMS=` to run them. Arm 66 hung all five consoles, arm 67 the two it
was run on (SCPH-1001, SCPH-7001).
