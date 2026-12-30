/*

MIT License

Copyright (c) 2020 PCSX-Redux authors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

*/

// Behaviour of the retail kernel's A/B-table library functions, called through
// the real BIOS. Each case states what the kernel does, including the
// off-by-one and restart bugs.

#include <stdint.h>

#include "common/psxlibc/setjmp.h"
#include "common/syscalls/syscalls.h"

// clang-format off

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

// OpenBIOS has a date of its own.
#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#include "kl-thunks.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

CESTER_BODY(
    static uint32_t s_heap[2048];
    static void klHeap(void) { syscall_userInitheap(s_heap, sizeof(s_heap)); }

    // Save/compare the exception-vector page. A refused kernel call must not
    // touch address 0; this is the positive control that nothing was written.
    static uint8_t s_vec[256];
    static void saveVectors(void) {
        volatile uint8_t *p = (volatile uint8_t *)0;
        for (int i = 0; i < 256; i++) s_vec[i] = p[i];
    }
    static int vectorsUnchanged(void) {
        volatile uint8_t *p = (volatile uint8_t *)0;
        int same = 1;
        for (int i = 0; i < 256; i++) {
            if (s_vec[i] == p[i]) continue;
            same = 0;
            p[i] = s_vec[i];  // put it back, so a failure does not crash the rest
        }
        return same;
    }
)

// Kernel version, printed for the log. The SCPH-1000 kernel has no A(B4h): its
// table entry is 0, so calling it would jump to address 0.
CESTER_MAYBE_TEST(kernelVersion, ti,
    if (*(volatile uint32_t *)(0x200 + 0xb4 * 4) == 0) {
        ramsyscall_printf("KERNEL without A(B4h)\n");
    } else {
        const char *ver = (const char *)kl_getSystemInfo(2);
        uint32_t date = kl_getSystemInfo(0);
        ramsyscall_printf("KERNEL date=%08x version=\"%s\"\n", date, ver ? ver : "(null)");
        cester_assert_int_eq(0x19, date >> 24);
    }
)

// A(2Ch) memmove. The backward path runs only on a true overlap, src<dst<src+len,
// and then transfers len+1 bytes: the byte at src[len] is also written to dst[len].
CESTER_TEST(memmoveOffByOne, ti,
    static uint8_t b[16];
    for (int i = 0; i < 16; i++) b[i] = i;
    // dst (b+2) sits inside src..src+len (b..b+4), so the backward path is used.
    void *r = kl_memmove(b + 2, b, 4);
    cester_assert_ptr_equal(b + 2, r);
    // The intended 4 bytes: b[0..3] -> b[2..5].
    cester_assert_int_eq(0, b[2]);
    cester_assert_int_eq(1, b[3]);
    cester_assert_int_eq(2, b[4]);
    cester_assert_int_eq(3, b[5]);
    // The bug: it also writes src[4] (original b[4]=4) into dst[4]=b[6], which a
    // correct 4-byte move would leave as 6.
    cester_assert_int_eq(4, b[6]);
    // Control: the next byte, b[7], is untouched.
    cester_assert_int_eq(7, b[7]);

    // Control: forward move (dst<src) copies exactly len, no extra byte.
    for (int i = 0; i < 16; i++) b[i] = i;
    kl_memmove(b, b + 4, 4);
    cester_assert_int_eq(4, b[0]);
    cester_assert_int_eq(7, b[3]);
    cester_assert_int_eq(4, b[4]);  // nothing written past the 4 bytes
)

// A(2Dh) memcmp / A(29h) bcmp. On a mismatch at byte N the kernel returns the
// difference of the bytes AFTER it, [a+N+1]-[b+N+1], not of the bytes at N.
CESTER_TEST(memcmpOffByOne, ti,
    static uint8_t a[4] = {1, 5, 9, 0};
    static uint8_t b[4] = {1, 7, 2, 0};
    // Mismatch at index 1 (5 vs 7). A correct memcmp returns 5-7<0. The kernel
    // returns a[2]-b[2] = 9-2 = 7.
    cester_assert_int_eq(7, kl_memcmp(a, b, 4));
    cester_assert_int_eq(7, kl_bcmp(a, b, 4));
    // Equal blocks return 0.
    cester_assert_int_eq(0, kl_memcmp(a, a, 4));
    // Null argument returns 0 and does not fault.
    cester_assert_int_eq(0, kl_memcmp((void *)0, b, 4));
    cester_assert_int_eq(0, kl_memcmp(a, (void *)0, 4));
)

// A(2Ah) memcpy / A(2Bh) memset: refuse a null destination and a length above
// 7FFFFFFFh, and return the incoming dst (memset returns 0 for len 0 or huge).
CESTER_TEST(memcpyMemsetNullHuge, ti,
    static uint8_t dst[8];
    static const uint8_t src[8] = {1, 2, 3, 4, 5, 6, 7, 8};

    saveVectors();
    // dst=0 is refused, returns 0, writes nothing over the vectors.
    cester_assert_ptr_equal((void *)0, kl_memcpy((void *)0, src, 4));
    cester_assert_ptr_equal((void *)0, kl_memset((void *)0, 0x55, 4));
    cester_assert_true(vectorsUnchanged());

    // len>7FFFFFFFh is refused (len is treated as signed). dst[0] stays.
    dst[0] = 0xAA;
    cester_assert_ptr_equal(dst, kl_memcpy(dst, src, 0x80000000u));
    cester_assert_int_eq(0xAA, dst[0]);
    cester_assert_ptr_equal((void *)0, kl_memset(dst, 0x55, 0x80000000u));
    cester_assert_int_eq(0xAA, dst[0]);

    // memset with len 0 returns 0; a normal fill returns dst.
    cester_assert_ptr_equal((void *)0, kl_memset(dst, 0x55, 0));
    cester_assert_ptr_equal(dst, kl_memset(dst, 0x55, 8));
    cester_assert_int_eq(0x55, dst[7]);
    // memcpy always returns dst, even for len 0.
    cester_assert_ptr_equal(dst, kl_memcpy(dst, src, 0));
)

// A(27h) bcopy swaps the memcpy argument order (src, dst, len), refuses when
// src is null, and returns src. A(28h) bzero fills zeros and returns dst.
CESTER_TEST(bcopyBzero, ti,
    static uint8_t dst[4];
    static const uint8_t src[4] = {9, 8, 7, 6};
    void *r = kl_bcopy(src, dst, 4);
    cester_assert_ptr_equal((void *)src, r);
    cester_assert_int_eq(9, dst[0]);
    cester_assert_int_eq(6, dst[3]);
    cester_assert_ptr_equal((void *)0, kl_bcopy((void *)0, dst, 4));
    cester_assert_int_eq(9, dst[0]);  // nothing copied from address 0
    cester_assert_int_eq(6, dst[3]);

    static uint8_t z[4] = {1, 2, 3, 4};
    cester_assert_ptr_equal(z, kl_bzero(z, 4));
    cester_assert_int_eq(0, z[0]);
    cester_assert_int_eq(0, z[3]);
)

// A(2Eh) memchr returns the address of the first match, or 0, refusing null.
CESTER_TEST(memchr, ti,
    static const uint8_t b[5] = {1, 2, 3, 2, 0};
    cester_assert_ptr_equal((void *)(b + 1), kl_memchr(b, 2, 5));
    cester_assert_ptr_equal((void *)0, kl_memchr(b, 7, 5));
    cester_assert_ptr_equal((void *)0, kl_memchr(b, 0, 4));
    // Look for a byte that is there, but not first, so that a search of address
    // 0 would find it and return something else than 0.
    // The asm hides the null pointer from gcc, which turns a plain load from it
    // into a trap.
    const volatile uint8_t *zero = (const volatile uint8_t *)0;
    __asm__("" : "+r"(zero));
    int at = 1;
    while (at < 63 && zero[at] == zero[0]) at++;
    cester_assert_int_ne(zero[0], zero[at]);
    cester_assert_ptr_equal((void *)0, kl_memchr((void *)0, zero[at], 64));
)

// A(15h) strcat / A(17h) strcmp / A(19h) strcpy refuse a null argument and
// return 0. strcmp's null rule is 0 both, -1 first, +1 second.
CESTER_TEST(strNullArgs, ti,
    static char buf[8] = "ab";
    saveVectors();
    cester_assert_ptr_equal((void *)0, syscall_strcat((void *)0, "x"));
    cester_assert_ptr_equal((void *)0, syscall_strcat(buf, (void *)0));
    cester_assert_ptr_equal((void *)0, syscall_strcpy((void *)0, "x"));
    cester_assert_ptr_equal((void *)0, syscall_strcpy(buf, (void *)0));
    cester_assert_true(vectorsUnchanged());
    cester_assert_int_eq(0, syscall_strcmp((void *)0, (void *)0));
    cester_assert_int_eq(-1, syscall_strcmp((void *)0, "x"));
    cester_assert_int_eq(1, syscall_strcmp("x", (void *)0));
)

// A(17h) strcmp returns [a+N]-[b+N] with the mismatching bytes sign-expanded,
// so a high byte (>=0x80) compares as negative.
CESTER_TEST(strcmpSign, ti,
    static const char hi[2] = {(char)0x80, 0};
    static const char lo[2] = {0x01, 0};
    // 0x80 sign-expands to -128, 0x01 stays 1: -128-1 = -129.
    cester_assert_int_eq(-129, syscall_strcmp(hi, lo));
    cester_assert_int_eq(129, syscall_strcmp(lo, hi));
    // Plain ASCII: 'Z'-'A' = 25, at the first differing byte.
    cester_assert_int_eq(25, syscall_strcmp("AZ", "AA"));
)

// A(18h) strncmp stops after maxlen bytes and reports equal for the window.
CESTER_TEST(strncmp, ti,
    cester_assert_int_eq(0, syscall_strncmp("abcX", "abcY", 3));
    cester_assert_cmp(syscall_strncmp("abcX", "abcY", 4), !=, 0);
)

// A(20h) strpbrk. On no match it returns 0 only when src[0] is 00h; for a
// non-empty src with no match it wrongly returns the incoming src pointer,
// the same value it gives for a match on the first character.
CESTER_TEST(strpbrkBug, ti,
    static const char src[] = "xyz";
    cester_assert_ptr_equal((void *)(src + 1), kl_strpbrk(src, "y"));
    // No match, non-empty src: returns src (the bug), not 0.
    cester_assert_ptr_equal((void *)src, kl_strpbrk(src, "q"));
    // Empty src: returns 0.
    cester_assert_ptr_equal((void *)0, kl_strpbrk("", "q"));
)

// A(21h) strspn / A(22h) strcspn. strspn counts the leading run of characters
// that ARE in the list; strcspn counts the leading run that are NOT.
CESTER_TEST(strspnStrcspn, ti,
    cester_assert_int_eq(2, kl_strspn("aabxaaaa", "a"));
    cester_assert_int_eq(0, kl_strcspn("aabxaaaa", "a"));
    cester_assert_int_eq(0, kl_strspn("aabxaaaa", "q"));
    cester_assert_int_eq(3, kl_strcspn("aabxaaaa", "x"));
)

// A(24h) strstr. Returns the address of a match, 0 otherwise, but the restart
// after a partial match is broken: it does not fall back to str+1, so it fails
// to find "aab" inside "aaab". The character that broke the match is not looked
// at again either: "ab" is not found in "aab". A substr of one character gives
// str itself if it is anywhere in it. An empty one is never found (returns 0).
CESTER_TEST(strstrBug, ti,
    static const char s[] = "aaab";
    cester_assert_ptr_equal((void *)(s + 2), kl_strstr(s, "ab"));
    cester_assert_ptr_equal((void *)0, kl_strstr(s, "aab"));
    cester_assert_ptr_equal((void *)0, kl_strstr(s, ""));
    static const char aab[] = "aab";
    cester_assert_ptr_equal((void *)0, kl_strstr(aab, "ab"));
    cester_assert_ptr_equal((void *)aab, kl_strstr(aab, "b"));
    cester_assert_ptr_equal((void *)0, kl_strstr(aab, "c"));
    static const char spaces[] = "x  EVENT_1 EVENT_2";
    cester_assert_ptr_equal((void *)(spaces + 10), kl_strstr(spaces, " EVENT_"));
)

// A(23h) strtok with a one-character separator list. The run-skip is buggy:
// after returning a fragment it skips one extra character, so the next
// fragment loses its first byte. ",,TEXT,,,END" with "," yields "", "EXT", ...
CESTER_TEST(strtokBug, ti,
    static char buf[] = ",,TEXT,,,END";
    char *a = kl_strtok(buf, ",");
    char *b = kl_strtok((void *)0, ",");
    char *c = kl_strtok((void *)0, ",");
    cester_assert_not_null(a);
    cester_assert_int_eq(0, (int)a[0]);       // first fragment is empty
    cester_assert_str_equal("EXT", b);         // 'T' of TEXT was skipped
    cester_assert_str_equal("ND", c);          // 'E' of END was skipped
)

// A(0Eh) abs. abs(0x80000000) overflows back to itself.
CESTER_TEST(absFn, ti,
    cester_assert_int_eq(5, kl_abs(-5));
    cester_assert_int_eq(5, kl_abs(5));
    cester_assert_int_eq(0, kl_abs(0));
    cester_assert_int_eq((int)0x80000000, kl_abs((int)0x80000000));
)

// A(25h) toupper / A(26h) tolower / A(0Ah) todigit over the ASCII range. The
// 80h..FFh entries are not letters, and are left out here.
CESTER_TEST(caseAscii, ti,
    for (int c = 0; c < 0x80; c++) {
        int up = (c >= 'a' && c <= 'z') ? c - 0x20 : c;
        int lo = (c >= 'A' && c <= 'Z') ? c + 0x20 : c;
        cester_assert_int_eq(up, kl_toupper(c));
        cester_assert_int_eq(lo, kl_tolower(c));
    }
    for (int c = '0'; c <= '9'; c++) cester_assert_int_eq(c - '0', kl_todigit(c));
    for (int c = 'A'; c <= 'Z'; c++) cester_assert_int_eq(c - 'A' + 10, kl_todigit(c));
    for (int c = 'a'; c <= 'z'; c++) cester_assert_int_eq(c - 'a' + 10, kl_todigit(c));
    // Any other 7-bit character returns 9,999,999.
    cester_assert_int_eq(9999999, kl_todigit('!'));
    cester_assert_int_eq(9999999, kl_todigit(' '));
)

// A(0Dh) strtol / A(0Ch) strtoul / A(10h) atoi / A(12h) atob: bases, prefixes,
// the prefix-overrides-base bug, the octal-leading-zero of atoi, and the swap
// of atob's return values.
CESTER_TEST(numberConversion, ti,
    char *end;
    // base 16 with "0b11": the 0b prefix wins and it reads binary 11 = 3.
    cester_assert_int_eq(3, kl_strtol("0b11", &end, 16));
    cester_assert_int_eq(0, *end);
    cester_assert_int_eq(31, kl_strtol("0x1F", &end, 16));
    cester_assert_int_eq(0, *end);
    cester_assert_int_eq(-10, kl_strtol("-10", &end, 10));
    cester_assert_int_eq(0, *end);
    cester_assert_int_eq(8, kl_strtol("o10", &end, 10));   // bare 'o' = octal
    // strtoul does not take '-', so "-10" parses nothing and returns 0.
    cester_assert_int_eq(0, (int)kl_strtoul("-10", &end, 10));
    cester_assert_int_eq(255, (int)kl_strtoul("0xff", &end, 16));
    // atoi defaults to base 10 but treats a leading 0 as octal.
    cester_assert_int_eq(10, kl_atoi("10"));
    cester_assert_int_eq(8, kl_atoi("010"));
    cester_assert_int_eq(16, kl_atoi("0x10"));
    cester_assert_int_eq(-5, kl_atoi("-5"));
    // atob returns the end pointer and writes the value through num_dst.
    static const char src[] = "42x";
    int v = -1;
    char *r = kl_atob(src, &v);
    cester_assert_int_eq(42, v);
    cester_assert_ptr_equal((void *)(src + 2), r);
)

// B(51h) Krom2RawAdd. Accepts Shift-JIS 8140h..84BEh (charset 2) and
// 889Fh..9872h (charset 3); everything else returns -1. The first
// character of each charset sits at a fixed ROM address.
CESTER_TEST(krom2RawAdd, ti,
    cester_assert_cmp((int)syscall_Krom2RawAdd(0x813F), ==, -1);
    cester_assert_cmp((int)syscall_Krom2RawAdd(0x8140), ==, (int)0xbfc66000);
    cester_assert_cmp((int)syscall_Krom2RawAdd(0x84BE), !=, -1);
    cester_assert_cmp((int)syscall_Krom2RawAdd(0x84BF), ==, -1);
    cester_assert_cmp((int)syscall_Krom2RawAdd(0x889E), ==, -1);
    cester_assert_cmp((int)syscall_Krom2RawAdd(0x889F), ==, (int)0xbfc69d68);
    cester_assert_cmp((int)syscall_Krom2RawAdd(0x9872), !=, -1);
    cester_assert_cmp((int)syscall_Krom2RawAdd(0x9873), ==, -1);
)

CESTER_BODY(
    static struct JmpBuf s_jb;
    static int s_n;
)

// A(13h) setjmp returns 0 on the direct call. A(14h) longjmp does not clamp its
// value to 1, so longjmp(buf, 0) makes setjmp return 0 a second time.
CESTER_TEST(setjmpLongjmpZero, ti,
    s_n = 0;
    int r = syscall_setjmp(&s_jb);
    s_n++;
    if (s_n == 1) {
        cester_assert_int_eq(0, r);     // first, direct return
        syscall_longjmp(&s_jb, 0);      // value 0 is NOT bumped to 1
    }
    cester_assert_int_eq(0, r);          // second return, still 0
    cester_assert_int_eq(2, s_n);
)

// A(33h) malloc / A(34h) free / A(37h) calloc / A(38h) realloc on a private
// heap. malloc returns 4-aligned blocks and rounds the size up to 4; calloc
// zero-fills; realloc grows the block where it is if the space behind it is free,
// and otherwise moves it, copying new_size bytes: more than the old block had.
CESTER_TEST(heapAllocators, ti,
    klHeap();
    void *a = syscall_userMalloc(1);          // rounded up to 4
    void *b = syscall_userMalloc(4);
    cester_assert_not_null(a);
    cester_assert_not_null(b);
    cester_assert_int_eq(0, ((uintptr_t)a) & 3);  // 4-byte aligned
    cester_assert_int_eq(0, ((uintptr_t)b) & 3);
    cester_assert_ptr_not_equal(a, b);
    syscall_userFree(a);
    syscall_userFree(b);

    klHeap();
    uint8_t *c = (uint8_t *)kl_calloc(4, 3);  // 12 bytes, zeroed
    cester_assert_not_null(c);
    for (int i = 0; i < 12; i++) cester_assert_int_eq(0, c[i]);

    klHeap();
    uint8_t *d = (uint8_t *)syscall_userMalloc(4);
    d[0] = 0x11; d[1] = 0x22; d[2] = 0x33; d[3] = 0x44;
    cester_assert_ptr_equal(d, kl_realloc(d, 16));  // free space behind it
    cester_assert_int_eq(0x11, d[0]);

    klHeap();
    d = (uint8_t *)syscall_userMalloc(4);
    d[0] = 0x11; d[1] = 0x22; d[2] = 0x33; d[3] = 0x44;
    uint8_t *g = (uint8_t *)syscall_userMalloc(4);  // in the way
    cester_assert_ptr_equal(d + 8, g);              // 4 bytes and a header
    g[0] = 0x5a;
    uint8_t *e = (uint8_t *)kl_realloc(d, 16);
    cester_assert_not_null(e);
    cester_assert_ptr_not_equal(d, e);
    cester_assert_int_eq(0x5a, e[8]);               // copied from g
    cester_assert_int_eq(0x11, e[0]);
    cester_assert_int_eq(0x44, e[3]);
)

// A(33h) malloc with no room left: FFFFFFFFh if the last block of the heap is in
// use, 0 if it is free.
CESTER_TEST(mallocFull, ti,
    klHeap();
    void *a = syscall_userMalloc(6000);
    cester_assert_not_null(a);
    cester_assert_uint_eq(0xffffffffu, (uint32_t)syscall_userMalloc(6000));
    syscall_userFree(a);
    cester_assert_uint_eq(0, (uint32_t)syscall_userMalloc(9000));
)

// A(38h) realloc at the end of the heap (8192 bytes here) stays in place only if
// about four times the added size is left: the space is counted in words, and
// compared with a number of bytes.
CESTER_TEST(reallocHeapEnd, ti,
    klHeap();
    uint8_t *d = (uint8_t *)syscall_userMalloc(4);
    cester_assert_ptr_equal(d, kl_realloc(d, 2044));
    klHeap();
    d = (uint8_t *)syscall_userMalloc(4);
    cester_assert_ptr_equal(d + 8, kl_realloc(d, 2048));  // moved behind the old block
)

// A(38h) realloc does not tell malloc about the memory it took at the end of the
// heap, so the next malloc that needs more of it writes into the grown block.
CESTER_TEST(mallocAfterReallocHeapEnd, ti,
    klHeap();
    uint32_t *d = (uint32_t *)syscall_userMalloc(4);
    cester_assert_ptr_equal(d, kl_realloc(d, 2044));
    for (int i = 0; i < 256; i++) d[i] = 0x5a5a0000 + i;
    uint32_t *m = (uint32_t *)syscall_userMalloc(4);
    int changed = 0;
    for (int i = 0; i < 256; i++) changed += d[i] != 0x5a5a0000 + i;
    ramsyscall_printf("REALLOC end: malloc=d+%d, %d words of d changed\n", (int)((uint8_t *)m - (uint8_t *)d),
                      changed);
    cester_assert_int_ne(0, changed);
    klHeap();
)

// A(38h) realloc into a free block behind the old one adds the two sizes, and
// forgets the 4 bytes of the header between them. The heap is then broken: the
// next header is looked for 4 bytes too low, in the last word of the block.
CESTER_TEST(reallocIntoFreeBlock, ti,
    klHeap();
    uint32_t *d = (uint32_t *)syscall_userMalloc(4);
    uint32_t *g = (uint32_t *)syscall_userMalloc(4);
    uint32_t *h = (uint32_t *)syscall_userMalloc(4);
    cester_assert_ptr_equal(d + 2, g);
    cester_assert_ptr_equal(d + 4, h);
    syscall_userFree(g);
    g[0] = 1;  // reads as the header of an empty free block, so nothing hangs
    cester_assert_ptr_equal(d, kl_realloc(d, 8));
    cester_assert_uint_eq(8, d[-1]);  // 12 bytes up to the header of h
    cester_assert_uint_eq(4, h[-1]);

    // Not enough: the block moves, but its old size has already been changed.
    klHeap();
    d = (uint32_t *)syscall_userMalloc(4);
    g = (uint32_t *)syscall_userMalloc(4);
    h = (uint32_t *)syscall_userMalloc(4);
    syscall_userFree(g);
    g[0] = 1;
    cester_assert_ptr_not_equal(d, kl_realloc(d, 64));
    cester_assert_uint_eq(8 | 1, d[-1]);  // free
    klHeap();
)

// A(3Fh) Printf format specs. The %n spec writes the number of characters
// emitted so far through its pointer argument, which gives the length of each
// result: widths, sign, the 0x prefix and the bases. The characters themselves
// are only in the log.
CESTER_TEST(printfSpecs, ti,
    int n;
    n = -1; ramsyscall_printf("%d%n", 12345, &n);       cester_assert_int_eq(5, n);
    n = -1; ramsyscall_printf("%05d%n", 42, &n);         cester_assert_int_eq(5, n);
    n = -1; ramsyscall_printf("%x%n", 0xDEAD, &n);       cester_assert_int_eq(4, n);
    n = -1; ramsyscall_printf("%o%n", 8, &n);            cester_assert_int_eq(2, n);   // "10"
    n = -1; ramsyscall_printf("%#x%n", 0xFF, &n);        cester_assert_int_eq(4, n);   // "0xff"
    n = -1; ramsyscall_printf("%+d%n", 7, &n);           cester_assert_int_eq(2, n);   // "+7"
    n = -1; ramsyscall_printf("%c%n", 'A', &n);          cester_assert_int_eq(1, n);
    n = -1; ramsyscall_printf("%s%n", "hello", &n);      cester_assert_int_eq(5, n);
    n = -1; ramsyscall_printf("%8d%n", 3, &n);           cester_assert_int_eq(8, n);
    n = -1; ramsyscall_printf("%u%n", 0xFFFFFFFFu, &n);  cester_assert_int_eq(10, n);  // 4294967295
)

// A(3Eh) puts with a null pointer prints the six letters "<NULL>". It returns
// nothing, so all this case checks is that the call comes back.
CESTER_TEST(putsNull, ti,
    syscall_puts((void *)0);
    cester_assert_true(1);
)
