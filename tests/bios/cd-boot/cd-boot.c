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

// Run from a disc by the kernel's own boot, not with -loadexe: prints what the
// SYSTEM.CNF of the disc turned into. The discs come from
// ../cd-conformance/make-disc.lua. With "loadexec" on its boot line the program
// starts the second copy of itself with LoadExec, and that one prints.
// s1-s7 are all bits set in any of these registers at the entry. Ayrton Senna
// Kart Duel 2 (Europe) counts on nulls there.
// s0 is the kernel's copy of the program's header, in KSEG1, and the first
// sector of the file is right before it. A program packed by UPX with
// --boot-only has its decompressor in that sector.

#include "common/hardware/pcsxhw.h"
#include "common/syscalls/syscalls.h"

uint32_t bioscall(uint32_t table, uint32_t index, ...);

#define LOADEXEC_STACK 0x801fff00

const uint32_t* g_header;

static const char* const s_commandLine = (const char*)0x180;

static int isLoadExec(void) {
    const char* arg = s_commandLine;
    for (const char* want = "loadexec"; *want; want++) {
        if (*arg++ != *want) return 0;
    }
    return 1;
}

static int isHeaderGood(void) {
    const uint32_t* sector = g_header - 512;
    if ((((uint32_t)g_header) >> 16) != 0xa000) return 0;
    if ((sector[0] != 0x582d5350) || (sector[1] != 0x45584520)) return 0;
    // The entry point, and the address and the size of the program.
    return (sector[4] == g_header[0]) && (sector[6] == g_header[2]) && (sector[7] == g_header[3]);
}

int main(int argc, char** argv, uint32_t sp, uint32_t saved) {
    if (isLoadExec() && (sp != LOADEXEC_STACK)) {
        bioscall(0xa0, 0x51, "cdrom:\\exe\\main.exe", LOADEXEC_STACK, 0, 0, 0);
    }
    int events = -1;
    int threads = -1;
    void* stack = (void*)-1;
    // Before any other kernel call, as the file system reads into that sector.
    int headerGood = isHeaderGood();
    bioscall(0xa0, 0x9d, &events, &threads, &stack, 0, 0);
    // Interrupts save the registers in the thread table. Where the kernel has
    // no memory for it, they go over its heap.
    uint32_t threadTable = *(volatile uint32_t*)0x110 & 0x1fffffff;
    uint32_t block = bioscall(0xb0, 0x00, 0x40, 0, 0, 0, 0) & 0x1fffffff;
    int safe = block && (block < 0x10000) && ((block >= (threadTable + 0xc0)) || ((block + 0x40) <= threadTable));
    ramsyscall_printf(
        "cd-boot: events %x threads %x (%s) stack %08x sp %08x a0 %x a1 %x s1-s7 %x header %s args [%s]\n", events,
        threads, safe ? "safe" : "no memory", stack, sp, argc, argv, saved, headerGood ? "good" : "bad", s_commandLine);
    pcsx_exit(0);
    while (1);
}
