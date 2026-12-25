/*

MIT License

Copyright (c) 2021 PCSX-Redux authors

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

#ifndef PCDRV_SEEK_SET
#define PCDRV_SEEK_SET 0  ///< For `PClseek`: from the start of the file.
#endif

#ifndef PCDRV_SEEK_CUR
#define PCDRV_SEEK_CUR 1  ///< For `PClseek`: from the current position.
#endif

#ifndef PCDRV_SEEK_END
#define PCDRV_SEEK_END 2  ///< For `PClseek`: from the end of the file.
#endif

/**
 * @file pcdrv.h
 * @brief Access to files on the host, from an emulator or a debugger.
 *
 * @details This is a reverse of the libsn pcdrv API. It doesn't make a lot of
 * sense. Each function is a `break` instruction that the host handles: without a
 * host to do so, the program gets a break exception. They all block.
 */

/**
 * @brief Starts the access to the files. To be called before the other
 * functions.
 *
 * @return 0 on success.
 */
static inline int PCinit() {
    register int r asm("v0");
    __asm__ volatile("break 0, 0x101\n" : "=r"(r) : : "v1");
    return r;
}

/**
 * @brief Creates a file, and opens it.
 *
 * @param name The name of the file on the host.
 * @param perms Not used.
 * @return The file handle, or -1.
 */
static inline int PCcreat(const char *name, int perms) {
    register const char *a0 asm("a0") = name;
    register const char *a1 asm("a1") = name;
    register int a2 asm("a2") = 0;
    register int v0 asm("v0");
    register int v1 asm("v1");
    // The host reads the name through a0: tell the compiler so the stores that
    // fill it are not dropped as dead.
    __asm__ volatile("break 0, 0x102\n" : "=r"(v0), "=r"(v1) : "r"(a0), "r"(a1), "r"(a2) : "memory");
    if (v0 == 0) return v1;
    return -1;
}

/**
 * @brief Opens a file.
 *
 * @param name The name of the file on the host.
 * @param flags The access mode, which goes to the host as it is.
 * @param perms Not used.
 * @return The file handle, or -1.
 */
static inline int PCopen(const char *name, int flags, int perms) {
    register int a2 asm("a2") = flags;
    register const char *a0 asm("a0") = name;
    register const char *a1 asm("a1") = name;
    register int v0 asm("v0");
    register int v1 asm("v1");
    // The host reads the name through a0: tell the compiler so the stores that
    // fill it are not dropped as dead.
    __asm__ volatile("break 0, 0x103\n" : "=r"(v0), "=r"(v1) : "r"(a0), "r"(a1), "r"(a2) : "memory");
    if (v0 == 0) return v1;
    return -1;
}

/**
 * @brief Closes a file.
 *
 * @param fd The file handle.
 * @return 0 on success, or -1.
 */
static inline int PCclose(int fd) {
    register int a0 asm("a0") = fd;
    register int a1 asm("a1") = fd;
    register int v0 asm("v0");
    __asm__ volatile("break 0, 0x104\n" : "=r"(v0) : "r"(a0), "r"(a1) : "v1");
    return v0;
}

/**
 * @brief Reads from a file, at its current position.
 *
 * @param fd The file handle.
 * @param buf Where to put the data.
 * @param len The number of bytes to read.
 * @return The number of bytes read, or -1.
 */
static inline int PCread(int fd, void *buf, int len) {
    register int a0 asm("a0") = 0;
    register int a1 asm("a1") = fd;
    register int a2 asm("a2") = len;
    register void *a3 asm("a3") = buf;
    register int v0 asm("v0");
    register int v1 asm("v1");
    __asm__ volatile("break 0, 0x105\n" : "=r"(v0), "=r"(v1) : "r"(a0), "r"(a1), "r"(a2), "r"(a3) : "memory");
    if (v0 == 0) return v1;
    return -1;
}

/**
 * @brief Writes to a file, at its current position.
 *
 * @param fd The file handle.
 * @param buf The data.
 * @param len The number of bytes to write.
 * @return The number of bytes written, or -1.
 */
static inline int PCwrite(int fd, const void *buf, int len) {
    register int a0 asm("a0") = 0;
    register int a1 asm("a1") = fd;
    register int a2 asm("a2") = len;
    register const void *a3 asm("a3") = buf;
    register int v0 asm("v0");
    register int v1 asm("v1");
    // The host reads the buffer through a3: tell the compiler so the stores that
    // fill it are not dropped as dead.
    __asm__ volatile("break 0, 0x106\n" : "=r"(v0), "=r"(v1) : "r"(a0), "r"(a1), "r"(a2), "r"(a3) : "memory");
    if (v0 == 0) return v1;
    return -1;
}

/**
 * @brief Moves the current position of a file.
 *
 * @param fd The file handle.
 * @param offset The distance to move by, in bytes.
 * @param wheel What it counts from: `PCDRV_SEEK_SET`, `PCDRV_SEEK_CUR` or
 * `PCDRV_SEEK_END`.
 * @return The new position from the start of the file, or -1.
 */
static inline int PClseek(int fd, int offset, int wheel) {
    register int a3 asm("a3") = wheel;
    register int a2 asm("a2") = offset;
    register int a0 asm("a0") = fd;
    register int a1 asm("a1") = fd;
    register int v0 asm("v0");
    register int v1 asm("v1");
    __asm__ volatile("break 0, 0x107\n" : "=r"(v0), "=r"(v1) : "r"(a0), "r"(a1), "r"(a2), "r"(a3));
    if (v0 == 0) return v1;
    return -1;
}

/**
 * @brief Ends the program, with an exit code for the host. This does not
 * return.
 *
 * @details Not a PCDRV call (code1 = 4, not 0), but the same monitor-break
 * plumbing, and the monitor's protocol groups it with PCDRV under "PCDRV and
 * exit": `break 4, 0` with the exit code in a0. The host reports it and, on
 * CONT, re-executes the same break; if a host resumes it any other way, this
 * spins on the instruction after the break instead of returning into the
 * program.
 */
static inline __attribute__((noreturn)) void PCexit(int code) {
    register int a0 asm("a0") = code;
    __asm__ volatile("break 4, 0\n" : : "r"(a0));
    for (;;) {
    }
}

/**
 * @brief The fall-through variant of `PCexit`: the same break, but it returns
 * when nothing catches it.
 *
 * @param code The exit code.
 */
static inline void PCexitBreak(int code) {
    register int a0 asm("a0") = code;
    __asm__ volatile("break 4, 0\n" : : "r"(a0) : "memory");
}
