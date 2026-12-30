/*

MIT License

Copyright (c) 2022 PCSX-Redux authors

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

#pragma once

#include <stdarg.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Prints a formatted string to a callback.
 *
 * @details This function behaves mostly as you'd expect from a typical
 * printf, with these differences:
 *
 * - The `=` flag, similar to `-`, centers the output in its field.
 * - `%b` prints an integer in binary.
 * - `%c` accepts a precision: how many times the character is repeated.
 * - `%'` works like `%c`, but takes the next character of the format string.
 *   `printf("%.78'-")` prints 78 minus signs, as `printf("%.78c", '-')` does.
 * - `%S` prints a string with its control characters in caret notation.
 *   Character 26, also known as EOF, becomes `^Z`.
 * - `%z` prints a string, and releases it with `libc_free()`.
 * - `%r` prints a number as an English ordinal: 1st, 2nd, and so on.
 * - `%#x` prints `0x0` for the value 0, and not `0`.
 * - `%f`, `%e` and `%a` print fixed point values. The scale is 4096 for `%f`
 *   and `%e`, and 1024 for `%a`, which suits angles. A `/` gives another one:
 *   `%8.3/255f` prints 8 characters, with 3 decimal places, for a scale of 255.
 *   `%e` takes the number as an unsigned one, the others as a signed one.
 *
 * The callback is called with a piece of the text, its length, and the opaque
 * pointer.
 *
 * @param func The callback function to use.
 * @param opaque The opaque pointer to pass to the callback.
 * @param fmt The format string.
 * @param ap The vararg list of arguments.
 * @return int The number of bytes written.
 */
int vxprintf(void (*func)(const char *, int, void *), void *opaque, const char *fmt, va_list ap);

/**
 * @brief Prints a formatted string to a string.
 *
 * @details This function is a helper around `vxprintf`, which will
 * print to a string, and otherwise behaves the same as normal
 * libc (v)sprintf.
 *
 * @param buf The buffer to print to.
 * @param fmt The format string.
 * @param ap The vararg list of arguments.
 * @return int The number of bytes written.
 */
int vsprintf(char *buf, const char *fmt, va_list ap);

/**
 * @brief Prints a formatted string to a length-limited string.
 *
 * @details This function is a helper around `vxprintf`, which will
 * print to a string, and otherwise behaves the same as normal
 * libc (v)snprintf.
 *
 * @param buf The buffer to print to.
 * @param n The maximum number of bytes to write, including the
 * terminating null byte.
 * @param fmt The format string.
 * @param ap The vararg list of arguments.
 * @return int The length of the whole string, also when `n` is too small for it.
 */
int vsnprintf(char *buf, size_t n, const char *fmt, va_list ap);

/**
 * @brief Prints a formatted string to a newly allocated string.
 *
 * @details This function is a helper around `vxprintf`, which will
 * print to a string, and otherwise behaves the same as normal
 * glibc (v)asprintf. The string will be allocated using
 * `libc_malloc()`, and must be freed using `libc_free()`.
 *
 * @param out The pointer to the string to allocate.
 * @param fmt The format string.
 * @param ap The vararg list of arguments.
 * @return int The number of bytes written.
 */
int vasprintf(char **out, const char *fmt, va_list ap);

#ifdef __cplusplus
}
#endif
