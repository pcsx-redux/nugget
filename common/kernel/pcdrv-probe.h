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

#pragma once

#include <stdint.h>

#include "common/kernel/pcdrv.h"
#include "common/kernel/threads.h"
#include "common/syscalls/syscalls.h"

// Whether something answers PCDRV calls, without crashing when nothing does,
// as PCDRV.md in ps1dev/standards describes it. A break nothing services makes
// the BIOS deliver event F0000010h/1000h before SystemError; the callback below
// is the lowest-priority break handler, and resumes after the break. Needs the
// BIOS kernel running. Returns 1 when a host answered PCinit, 0 otherwise.

static volatile int s_pcdrvProbeNoHost;

static void pcdrvProbeCallback(void) {
    s_pcdrvProbeNoHost = 1;
    struct Process* process = *(struct Process**)0x108;
    process->thread->registers.returnPC += 4;
    syscall_returnFromException();
}

static inline int PCprobe(void) {
    int wasEnabled = enterCriticalSection();
    uint32_t event = syscall_openEvent(0xf0000010, 0x1000, 0x1000, pcdrvProbeCallback);
    if (event != 0xffffffff) syscall_enableEvent(event);
    if (wasEnabled) leaveCriticalSection();
    // Without the callback, a break nothing services ends in SystemError.
    if (event == 0xffffffff) return 0;
    s_pcdrvProbeNoHost = 0;
    // v0 starts at -1, so a break resumed with the registers untouched does
    // not read as a host's 0.
    int r;
    __asm__ volatile("li $v0, -1\nbreak 0, 0x101\nmove %0, $v0\n" : "=r"(r) : : "v0", "v1");
    syscall_closeEvent(event);
    return !s_pcdrvProbeNoHost && (r == 0);
}
