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

#include <limits.h>
#include <stddef.h>
#include <stdint.h>

#include "common/psxlibc/ctype.h"
#include "common/psxlibc/string.h"

int psxdummy() { return 0; }

int psxtodigit(int c) {
    c &= 0xff;
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'z') return c - 'a' + 10;
    if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
    return 9999999;
}

int psxabs(int j) {
    if (j >= 0) return j;
    return -j;
}

// The A0 number parser the retail kernel exposes: it accepts a leading '-'
// only (never '+'), recognises the "0x", "0b" and "o" prefixes no matter what
// base was asked for, falls back to base 10 for base 0 or an out-of-range
// base, accumulates in 32 bits and wraps instead of clamping. The end pointer
// is left wherever scanning stopped, even when no digit was consumed. All of it
// as measured on an SCPH-5501's kernel.
static unsigned long numParse(const char *nptr, char **endptr, int base, int allowSign) {
    const char *s = nptr;
    int negative = 0;
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\v' || *s == '\f' || *s == '\r') s++;
    if (allowSign && *s == '-') {
        negative = 1;
        s++;
    }
    int effective;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        effective = 16;
        s += 2;
    } else if (s[0] == '0' && (s[1] == 'b' || s[1] == 'B')) {
        effective = 2;
        s += 2;
    } else if (s[0] == 'o' || s[0] == 'O') {
        effective = 8;
        s += 1;
    } else {
        effective = (base >= 2 && base <= 36) ? base : 10;
    }
    unsigned long acc = 0;
    for (;; s++) {
        int c = (unsigned char)*s, d;
        if (c >= '0' && c <= '9') {
            d = c - '0';
        } else if (c >= 'a' && c <= 'z') {
            d = c - 'a' + 10;
        } else if (c >= 'A' && c <= 'Z') {
            d = c - 'A' + 10;
        } else {
            break;
        }
        if (d >= effective) break;
        acc = acc * effective + d;
    }
    if (endptr) *endptr = (char *)s;
    return negative ? (unsigned long)(0UL - acc) : acc;
}

long strtol(const char *nptr, char **endptr, int base) { return (long)numParse(nptr, endptr, base, 1); }

unsigned long strtoul(const char *nptr, char **endptr, int base) { return numParse(nptr, endptr, base, 0); }

// atoi/atol: like the parser above but with no explicit base, treating a bare
// leading '0' as octal (where strtol with base 0 stays decimal) and not
// knowing the "o" prefix. Signed, wrapping, as measured on retail.
static long atoiParse(const char *s) {
    int negative = 0;
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\v' || *s == '\f' || *s == '\r') s++;
    if (*s == '-') {
        negative = 1;
        s++;
    }
    int effective;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        effective = 16;
        s += 2;
    } else if (s[0] == '0' && (s[1] == 'b' || s[1] == 'B')) {
        effective = 2;
        s += 2;
    } else if (s[0] == '0') {
        effective = 8;
    } else {
        effective = 10;
    }
    unsigned long acc = 0;
    for (;; s++) {
        int c = (unsigned char)*s, d;
        if (c >= '0' && c <= '9') {
            d = c - '0';
        } else if (c >= 'a' && c <= 'z') {
            d = c - 'a' + 10;
        } else if (c >= 'A' && c <= 'Z') {
            d = c - 'A' + 10;
        } else {
            break;
        }
        if (d >= effective) break;
        acc = acc * effective + d;
    }
    return (long)(negative ? (unsigned long)(0UL - acc) : acc);
}

int psxatoi(const char *s) { return (int)atoiParse(s); }

long psxatol(const char *s) { return atoiParse(s); }

char *psxatob(char *str, int *result) {
    char *endp;
    *result = strtol(str, &endp, 10);
    return endp;
}

// Retail strpbrk returns the first matching character, but on no match it
// returns the source pointer (not NULL), and NULL only when the source was
// already empty. Measured on retail.
const char *psxstrpbrk(const char *src, const char *accepted) {
    if (!src) return NULL;
    const char *s = src;
    char c;
    while ((c = *s)) {
        const char *a = accepted;
        char d;
        while ((d = *a++)) {
            if (c == d) return s;
        }
        s++;
    }
    return (s == src) ? NULL : src;
}

// strspn/strcspn return the length of the initial run of the source that is
// (respectively is not) made of characters from the set.
unsigned psxstrspn(const char *s, const char *accepted) {
    const char *p = s;
    while (*p) {
        const char *a = accepted;
        char c = *p, found = 0;
        while (*a) {
            if (*a++ == c) {
                found = 1;
                break;
            }
        }
        if (!found) break;
        p++;
    }
    return (unsigned)(p - s);
}

unsigned psxstrcspn(const char *s, const char *rejected) {
    const char *p = s;
    while (*p) {
        const char *r = rejected;
        char c = *p, hit = 0;
        while (*r) {
            if (*r++ == c) {
                hit = 1;
                break;
            }
        }
        if (hit) break;
        p++;
    }
    return (unsigned)(p - s);
}

// strtok works on a 256-byte copy, so the caller's buffer is left untouched.
// The retail one does not skip a run of separators properly. When the list is
// one character, repeated or not, it skips the run and then drops the first
// character of the next fragment. With different characters in the list it
// skips nothing, so extra separators come back as empty fragments. Retail can
// also run past the end of the string and return what it finds there; this one
// stops at the end.
static char s_strtokBuf[256];
static char *s_strtokPtr;
static int strtokIsDelim(char c, const char *delim) {
    while (*delim) {
        if (*delim++ == c) return 1;
    }
    return 0;
}
char *psxstrtok(char *str, const char *delim) {
    if (str) {
        int i = 0;
        while (i < 255 && str[i]) {
            s_strtokBuf[i] = str[i];
            i++;
        }
        s_strtokBuf[i] = 0;
        s_strtokPtr = s_strtokBuf;
    }
    char *s = s_strtokPtr;
    if (!s || !*s) return NULL;
    char *token = s;
    while (*s && !strtokIsDelim(*s, delim)) s++;
    if (*s) {
        *s++ = 0;
        const char *same = delim;
        while (*same == delim[0]) same++;
        if (*same == 0) {
            while (*s && *s == delim[0]) s++;
            if (*s) s++;
        }
    }
    s_strtokPtr = s;
    return token;
}

const void *psxbcopy(const void *src, void *dst, int n) {
    if (!src) return NULL;
    if (n < 0) return src;
    memcpy(dst, src, n);
    return src;
}

const void *psxbzero(void *ptr, int n) {
    if (!ptr || n <= 0) return NULL;
    memset(ptr, 0, n);
    return ptr;
}

// Retail memcmp/bcmp return the signed difference of the bytes one position
// PAST the first mismatch, not of the mismatching bytes themselves, and 0 for
// a NULL operand or a non-positive length (psx-spx
// memory-fill-copy-compare-slow.md). Kept bug-for-bug.
int psxbcmp(const void *s1_, const void *s2_, int n) {
    if (!s1_ || !s2_) return 0;
    const unsigned char *s1 = (const unsigned char *)s1_;
    const unsigned char *s2 = (const unsigned char *)s2_;
    for (int i = 0; i < n; i++) {
        if (s1[i] != s2[i]) return (int)s1[i + 1] - (int)s2[i + 1];
    }
    return 0;
}

static uint32_t s_currentSeed;
uint32_t psxrand() {
    s_currentSeed = s_currentSeed * 1103515245 + 12345;
    return (s_currentSeed >> 16) & 0x7fff;
}

void psxsrand(uint32_t seed) { s_currentSeed = seed; }

const void *psxlsearch(const char *key, const char *base, int nmemb, size_t size,
                       int (*compar)(const char *, const char *)) {
    for (; nmemb-- > 0; base += size) {
        if (compar(key, base) == 0) return base;
    }
    return NULL;
}

// Retail bsearch probes the START of each half, not its midpoint, so it misses
// most elements of a sorted array and can read one slot past the end. The
// comparison sequence and the returned element are the ones measured.
const void *psxbsearch(const char *key, const char *base, int nmemb, size_t size,
                       int (*compar)(const char *, const char *)) {
    const char *p = base;
    int n = nmemb;
    while (n > 0) {
        int r = compar(p, key);
        int half = n / 2;
        if (r < 0) {
            p += (half + 1) * size;
            n -= half + 1;
        } else {
            n = half;
        }
    }
    return compar(p, key) == 0 ? p : NULL;
}

char *psxstrcat(char *dst, const char *src) {
    if (!dst || !src) return NULL;
    char *r = dst;
    while (*dst) dst++;
    while ((*dst++ = *src++));
    return r;
}

// strncat refuses NULL pointers, and a count of zero or less appends nothing.
char *psxstrncat(char *dst, const char *src, int n) {
    if (!dst || !src) return NULL;
    char *r = dst;
    while (*dst) dst++;
    int i = 0;
    for (; i < n && src[i]; i++) dst[i] = src[i];
    dst[i] = 0;
    return r;
}

// strcmp/strncmp compare bytes sign-extended (a high-bit byte is negative) and
// return c1 - c2, as retail does. NULL handling: (NULL, s) is -1, (s, NULL)
// is 1, (NULL, NULL) is 0.
int psxstrcmp(const char *s1, const char *s2) {
    if (!s1) return s2 ? -1 : 0;
    if (!s2) return 1;
    for (;;) {
        int c1 = *(const signed char *)s1++;
        int c2 = *(const signed char *)s2++;
        if (c1 != c2) return c1 - c2;
        if (c1 == 0) return 0;
    }
}

int psxstrncmp(const char *s1, const char *s2, int n) {
    if (!s1) return s2 ? -1 : 0;
    if (!s2) return 1;
    for (int i = 0; i < n; i++) {
        int c1 = *(const signed char *)s1++;
        int c2 = *(const signed char *)s2++;
        if (c1 != c2) return c1 - c2;
        if (c1 == 0) return 0;
    }
    return 0;
}

char *psxstrcpy(char *dst, const char *src) {
    if (!dst || !src) return NULL;
    char *r = dst;
    while ((*dst++ = *src++));
    return r;
}

// strncpy takes a signed count: a negative count copies nothing (retail does
// not wrap it to a huge unsigned length).
char *psxstrncpy(char *dst, const char *src, int n) {
    if (!dst || !src) return NULL;
    char *r = dst;
    int i = 0;
    for (; i < n && src[i]; i++) dst[i] = src[i];
    for (; i < n; i++) dst[i] = 0;
    return r;
}

int psxstrlen(const char *s) {
    if (!s) return 0;
    const char *p = s;
    while (*p++);
    return p - s - 1;
}

// Retail strstr does not back up the haystack after a partial match, so it
// cannot find "aab" in "aaab", and an empty needle yields NULL. Kept as
// measured.
char *psxstrstr(const char *haystack, const char *needle) {
    if (!haystack || !needle || !*needle) return NULL;
    const char *h = haystack;
    while (*h) {
        const char *a = h, *b = needle;
        while (*b && *a == *b) {
            a++;
            b++;
        }
        if (!*b) return (char *)h;
        if (a == h) {
            h++;
        } else {
            h = a;
        }
    }
    return NULL;
}

// A0 memcpy/memset/memchr take a signed length and guard NULL, where the clean
// crt0/string.h versions take size_t. memset returns NULL for a non-positive
// length, memcpy returns the destination unchanged.
void *psxmemcpy(void *dst_, const void *src_, int n) {
    unsigned char *dst = (unsigned char *)dst_;
    const unsigned char *src = (const unsigned char *)src_;
    if (dst && n > 0) {
        for (int i = 0; i < n; i++) dst[i] = src[i];
    }
    return dst_;
}

// When the destination starts inside the source, retail memmove copies
// backwards, and copies one byte more than asked: len + 1 bytes. Forwards it is
// memcpy.
void *psxmemmove(void *dst_, const void *src_, int n) {
    unsigned char *dst = (unsigned char *)dst_;
    const unsigned char *src = (const unsigned char *)src_;
    if (!dst || n <= 0 || dst <= src || dst >= src + n) return psxmemcpy(dst_, src_, n);
    for (int i = n; i >= 0; i--) dst[i] = src[i];
    return dst_;
}

void *psxmemset(void *ptr, int c, int n) {
    if (!ptr || n <= 0) return NULL;
    unsigned char *p = (unsigned char *)ptr;
    for (int i = 0; i < n; i++) p[i] = (unsigned char)c;
    return ptr;
}

const void *psxmemchr(const void *s_, int c, int n) {
    if (!s_ || n <= 0) return NULL;
    const unsigned char *s = (const unsigned char *)s_;
    unsigned char ch = (unsigned char)c;
    for (int i = 0; i < n; i++) {
        if (s[i] == ch) return s + i;
    }
    return NULL;
}

// Retail qsort is a median-of-the-middle quicksort whose partition order fixes
// the arrangement of equal elements; it is reproduced exactly. The retail one
// allocates scratch from the heap for each swap; this one swaps in place and
// needs no heap.
static void qsortSwap(char *a, char *b, size_t size) {
    for (size_t i = 0; i < size; i++) {
        char t = a[i];
        a[i] = b[i];
        b[i] = t;
    }
}
static void qsortRec(char *base, int lo, int hi, size_t size, int (*compar)(const char *, const char *)) {
    if (lo >= hi) return;
    char *pivot = base + (size_t)hi * size;
    qsortSwap(base + (size_t)(lo + (hi - lo) / 2) * size, pivot, size);
    int i = lo, j = hi - 1;
    for (;;) {
        // The bound matters when compar never says "equal": Blood Omen - Legacy of
        // Kain (USA) has one that says "smaller" for the pivot itself.
        while (compar(base + (size_t)i * size, pivot) < 0 && i <= j) i++;
        while (j > i && compar(base + (size_t)j * size, pivot) > 0) j--;
        if (i >= j) break;
        qsortSwap(base + (size_t)i * size, base + (size_t)j * size, size);
        i++;
        j--;
    }
    qsortSwap(base + (size_t)i * size, pivot, size);
    qsortRec(base, lo, i - 1, size, compar);
    qsortRec(base, i + 1, hi, size, compar);
}
void psxqsort(char *base, int nmemb, size_t size, int (*compar)(const char *, const char *)) {
    qsortRec(base, 0, nmemb - 1, size, compar);
}
