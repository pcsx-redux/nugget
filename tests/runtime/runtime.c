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

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "common/crt0/init-array.h"
#include "common/hardware/pcsxcmd.h"
#include "common/hardware/pcsxhw.h"
#include "common/kernel/pcdrv.h"
#include "common/syscalls/syscalls.h"

// vasprintf in common/libc/xprintf.c copies with __builtin_strcpy, which
// becomes a call, and nothing else here provides one.
char *strcpy(char *dst, const char *src) {
    char *r = dst;
    while ((*dst++ = *src++));
    return r;
}

struct FILE {
    int fd;
};

static FILE s_stdout = {1};
static FILE s_stderr = {2};
FILE *stdout = &s_stdout;
FILE *stderr = &s_stderr;

// The report stream also goes to the tty, so the log still carries it.
#define REPORT_FD 3
static FILE s_report = {REPORT_FD};

static void ttyOut(const char *str, int size, void *opaque) {
    while (size--) syscall_putchar(*str++);
}

// Hands a chunk of the report to the emulator. A test can define its own to
// pass the chunk from somewhere else, as tooling/report-scratchpad does.
__attribute__((weak)) void tests_reportWrite(const char *str, int size) { pcsx_reportWrite(str, size); }

// The name after --out in the arguments the PCDRV host passes, or NULL. snitch
// takes the same option, so a host starts both kinds of tests alike:
//   --reporter xml --out <file>
static const char *s_reportName;
static int s_reportFile = -1;

static const char *reportName(void) {
    // Defined by crt0/args.c, which a test may leave out.
    extern char **__crt0_argv __attribute__((weak));
    static const char option[] = "--out";
    if (!&__crt0_argv) return NULL;
    for (char **arg = __crt0_argv; *arg; arg++) {
        unsigned i = 0;
        while (((*arg)[i] == option[i]) && option[i]) i++;
        if ((*arg)[i] == option[i]) return arg[1];
    }
    return NULL;
}

static void reportOut(const char *str, int size, void *opaque) {
    if (!s_reportName) {
        tests_reportWrite(str, size);
    } else if (size > 0) {
        // Opened by the first write, since a PCinit in a test may close every
        // open file.
        if (s_reportFile == -1) {
            s_reportFile = PCcreat(s_reportName, 0);
            if (s_reportFile < 0) {
                s_reportFile = -2;
                ramsyscall_printf("Cannot create the report %s\n", s_reportName);
            }
        }
        if (s_reportFile >= 0) PCwrite(s_reportFile, str, size);
    }
    ttyOut(str, size, opaque);
}

int vdprintf(int fd, const char *fmt, va_list ap) {
    return vxprintf(fd == REPORT_FD ? reportOut : ttyOut, NULL, fmt, ap);
}

// cester writes its junitxml report here when the arguments name a file for it,
// or the emulator collects one; see CESTER_REPORT_STREAM in common.mk.
FILE *tests_reportStream(void) {
    s_reportName = reportName();
    if (s_reportName) {
        // A test that never gets to its report leaves this empty file, and not
        // the report of an earlier run.
        int fd = PCcreat(s_reportName, 0);
        if (fd >= 0) PCclose(fd);
        return &s_report;
    }
    if (!pcsx_present() || !pcsx_reportWrite(NULL, 0)) return NULL;
    return &s_report;
}
int vfprintf(FILE *stream, const char *fmt, va_list ap) { return vdprintf(stream->fd, fmt, ap); }

// Trap into the resident debugger with the exit code in $a0 via break
// category 4. Categories 0/6/7/14 are taken (pcdrv / compiler overflow /
// compiler divide-by-zero / psyqo), so 4 is free. On hardware this halts
// the program (Unirom reports HLTD) and leaves the exit code readable in
// $a0, giving the host a deterministic end-of-binary signal instead of a
// printed sentinel string. On the emulator pcsx_exit() has already exited,
// so this is never reached there.
void exit(int code) {
    if (s_reportFile >= 0) PCclose(s_reportFile);
    pcsx_exit(code);
    PCexitBreak(code);
    syscall__exit(code);
    while (1);
}

int main(int argc, char **argv);

// Entry point from common/crt0/crt0cxx.s. cxxglue.c's ends on pcsx_exit, which
// does nothing on a console: a test has to reach the exit break.
void cxxmain(int argc, char **argv) {
    crt0_runInitArrays();
    exit(main(argc, argv));
}
