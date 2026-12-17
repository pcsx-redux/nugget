/*

MIT License

Copyright (c) 2026 PCSX-Redux authors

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

// The program's argc and argv, read from the PCDRV host's args:// name (see
// PCDRV.md in ps1dev/standards). crt0.s, crt0cxx.s and the tests runtime call
// __crt0_args when this file is linked, and fall back to argc 1 and argv
// {"PSX.EXE"} when it is not. The same fallback applies when no host answers,
// the host has no arguments, or they do not fit below.

#include <stdint.h>

#include "common/kernel/pcdrv-probe.h"

#define CRT0_ARGS_BYTES 1024
#define CRT0_ARGS_MAX 32

static char s_argsBuffer[CRT0_ARGS_BYTES];
static char* s_argv[CRT0_ARGS_MAX + 1];
static char s_progname[] = "PSX.EXE";

char** __crt0_argv;

static int readArgs(void) {
    int fd = PCopen("args://", 0, 0);
    if (fd < 0) return -1;
    int size = 0;
    while (size < CRT0_ARGS_BYTES) {
        int r = PCread(fd, s_argsBuffer + size, CRT0_ARGS_BYTES - size);
        if (r <= 0) break;
        size += r;
    }
    if (size == CRT0_ARGS_BYTES) {
        // Full: one more byte means the arguments do not fit.
        char extra;
        if (PCread(fd, &extra, 1) > 0) size = -1;
    }
    PCclose(fd);
    return size;
}

int __crt0_args(void) {
    s_argv[0] = s_progname;
    s_argv[1] = 0;
    __crt0_argv = s_argv;
    if (!PCprobe()) return 1;
    int size = readArgs();
    if ((size <= 0) || (s_argsBuffer[size - 1] != 0)) return 1;
    int argc = 0;
    for (int i = 0; i < size; argc++) {
        if (argc == CRT0_ARGS_MAX) {
            s_argv[0] = s_progname;
            s_argv[1] = 0;
            return 1;
        }
        s_argv[argc] = s_argsBuffer + i;
        while (s_argsBuffer[i]) i++;
        i++;
    }
    s_argv[argc] = 0;
    return argc;
}
