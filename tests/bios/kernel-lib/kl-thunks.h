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

// A/B-table thunks the shared syscalls header does not expose, in a guarded
// header so the top-level asm thunks expand once even though cester re-includes
// the test source.

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "common/syscalls/syscalls.h"

// clang-format off

// Thunks the shared header does not expose. Same form as the ones it does.
NUGGET_BIOS_THUNK(kl_memmove, 0xa0, 0x2c)
NUGGET_BIOS_EXTERN void *__nugget_bios_kl_memmove(void *dst, const void *src, size_t n);
NUGGET_BIOS_THUNK(kl_memcmp, 0xa0, 0x2d)
NUGGET_BIOS_EXTERN int __nugget_bios_kl_memcmp(const void *a, const void *b, size_t n);
NUGGET_BIOS_THUNK(kl_memchr, 0xa0, 0x2e)
NUGGET_BIOS_EXTERN void *__nugget_bios_kl_memchr(const void *s, int c, size_t n);
NUGGET_BIOS_THUNK(kl_bcopy, 0xa0, 0x27)
NUGGET_BIOS_EXTERN void *__nugget_bios_kl_bcopy(const void *src, void *dst, size_t n);
NUGGET_BIOS_THUNK(kl_bzero, 0xa0, 0x28)
NUGGET_BIOS_EXTERN void *__nugget_bios_kl_bzero(void *dst, size_t n);
NUGGET_BIOS_THUNK(kl_bcmp, 0xa0, 0x29)
NUGGET_BIOS_EXTERN int __nugget_bios_kl_bcmp(const void *a, const void *b, size_t n);
NUGGET_BIOS_THUNK(kl_memcpy, 0xa0, 0x2a)
NUGGET_BIOS_EXTERN void *__nugget_bios_kl_memcpy(void *dst, const void *src, size_t n);
NUGGET_BIOS_THUNK(kl_memset, 0xa0, 0x2b)
NUGGET_BIOS_EXTERN void *__nugget_bios_kl_memset(void *dst, int c, size_t n);
NUGGET_BIOS_THUNK(kl_strpbrk, 0xa0, 0x20)
NUGGET_BIOS_EXTERN char *__nugget_bios_kl_strpbrk(const char *s, const char *list);
NUGGET_BIOS_THUNK(kl_strspn, 0xa0, 0x21)
NUGGET_BIOS_EXTERN size_t __nugget_bios_kl_strspn(const char *s, const char *list);
NUGGET_BIOS_THUNK(kl_strcspn, 0xa0, 0x22)
NUGGET_BIOS_EXTERN size_t __nugget_bios_kl_strcspn(const char *s, const char *list);
NUGGET_BIOS_THUNK(kl_strtok, 0xa0, 0x23)
NUGGET_BIOS_EXTERN char *__nugget_bios_kl_strtok(char *s, const char *list);
NUGGET_BIOS_THUNK(kl_strstr, 0xa0, 0x24)
NUGGET_BIOS_EXTERN char *__nugget_bios_kl_strstr(const char *s, const char *sub);
NUGGET_BIOS_THUNK(kl_abs, 0xa0, 0x0e)
NUGGET_BIOS_EXTERN int __nugget_bios_kl_abs(int v);
NUGGET_BIOS_THUNK(kl_todigit, 0xa0, 0x0a)
NUGGET_BIOS_EXTERN int __nugget_bios_kl_todigit(int c);
NUGGET_BIOS_THUNK(kl_toupper, 0xa0, 0x25)
NUGGET_BIOS_EXTERN int __nugget_bios_kl_toupper(int c);
NUGGET_BIOS_THUNK(kl_tolower, 0xa0, 0x26)
NUGGET_BIOS_EXTERN int __nugget_bios_kl_tolower(int c);
NUGGET_BIOS_THUNK(kl_strtol, 0xa0, 0x0d)
NUGGET_BIOS_EXTERN long __nugget_bios_kl_strtol(const char *s, char **end, int base);
NUGGET_BIOS_THUNK(kl_strtoul, 0xa0, 0x0c)
NUGGET_BIOS_EXTERN unsigned long __nugget_bios_kl_strtoul(const char *s, char **end, int base);
NUGGET_BIOS_THUNK(kl_atoi, 0xa0, 0x10)
NUGGET_BIOS_EXTERN int __nugget_bios_kl_atoi(const char *s);
NUGGET_BIOS_THUNK(kl_atob, 0xa0, 0x12)
NUGGET_BIOS_EXTERN char *__nugget_bios_kl_atob(const char *s, int *dst);
NUGGET_BIOS_THUNK(kl_calloc, 0xa0, 0x37)
NUGGET_BIOS_EXTERN void *__nugget_bios_kl_calloc(size_t x, size_t y);
NUGGET_BIOS_THUNK(kl_realloc, 0xa0, 0x38)
NUGGET_BIOS_EXTERN void *__nugget_bios_kl_realloc(void *old, size_t n);
NUGGET_BIOS_THUNK(kl_getSystemInfo, 0xa0, 0xb4)
NUGGET_BIOS_EXTERN uint32_t __nugget_bios_kl_getSystemInfo(int index);

#define kl_memmove(a, b, c) __nugget_bios_kl_memmove(a, b, c)
#define kl_memcmp(a, b, c) __nugget_bios_kl_memcmp(a, b, c)
#define kl_memchr(a, b, c) __nugget_bios_kl_memchr(a, b, c)
#define kl_bcopy(a, b, c) __nugget_bios_kl_bcopy(a, b, c)
#define kl_bzero(a, b) __nugget_bios_kl_bzero(a, b)
#define kl_bcmp(a, b, c) __nugget_bios_kl_bcmp(a, b, c)
#define kl_memcpy(a, b, c) __nugget_bios_kl_memcpy(a, b, c)
#define kl_memset(a, b, c) __nugget_bios_kl_memset(a, b, c)
#define kl_strpbrk(a, b) __nugget_bios_kl_strpbrk(a, b)
#define kl_strspn(a, b) __nugget_bios_kl_strspn(a, b)
#define kl_strcspn(a, b) __nugget_bios_kl_strcspn(a, b)
#define kl_strtok(a, b) __nugget_bios_kl_strtok(a, b)
#define kl_strstr(a, b) __nugget_bios_kl_strstr(a, b)
#define kl_abs(a) __nugget_bios_kl_abs(a)
#define kl_todigit(a) __nugget_bios_kl_todigit(a)
#define kl_toupper(a) __nugget_bios_kl_toupper(a)
#define kl_tolower(a) __nugget_bios_kl_tolower(a)
#define kl_strtol(a, b, c) __nugget_bios_kl_strtol(a, b, c)
#define kl_strtoul(a, b, c) __nugget_bios_kl_strtoul(a, b, c)
#define kl_atoi(a) __nugget_bios_kl_atoi(a)
#define kl_atob(a, b) __nugget_bios_kl_atob(a, b)
#define kl_calloc(a, b) __nugget_bios_kl_calloc(a, b)
#define kl_realloc(a, b) __nugget_bios_kl_realloc(a, b)
#define kl_getSystemInfo(a) __nugget_bios_kl_getSystemInfo(a)
