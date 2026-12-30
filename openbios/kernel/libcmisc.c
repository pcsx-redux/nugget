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

const void *psxbzero(void *ptr, int n) {
    if (!ptr || n <= 0) return NULL;
    memset(ptr, 0, n);
    return ptr;
}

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

// Retail strstr goes through the haystack once. The character that breaks a
// partial match is not compared with the needle's first one, so it cannot find
// "aab" in "aaab" nor "ab" in "aab". It notes where a match starts only when
// there is more of the needle to come: a needle of one character gives the
// haystack itself. An empty needle yields NULL. Kept as measured. Dexter's
// Laboratory - Mandark's Lab (USA) reads its levels with it.
char *psxstrstr(const char *haystack, const char *needle) {
    if (!haystack || !needle || !*needle) return NULL;
    const char *start = haystack, *n = needle;
    for (const char *h = haystack; *h; h++) {
        if (*h != *n) {
            n = needle;
            continue;
        }
        if (!n[1]) return (char *)start;
        if (n == needle) start = h;
        n++;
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
