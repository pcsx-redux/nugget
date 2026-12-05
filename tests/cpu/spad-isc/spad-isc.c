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

/*
 * What a scratchpad access does while COP0 SR.IsC is set, for a given BCC
 * (FFFE0130h) value.
 *
 * Before each arm the scratchpad word at 1F800000h holds a seed, and the
 * i-cache line with the same index (line 0, word 0) holds a different code
 * word, written in code mode (BCC 0001E908h, IsC) through a page-aligned
 * buffer, with the line's tag cleared to valid 0. The arm runs one access
 * from uncached code (probe.s, spad_op) at 1F800000h or its KSEG0 alias
 * 9F800000h. Afterwards the scratchpad word is read normally, the code word
 * in code mode and the tag in tag test mode (BCC 0001E90Ch, IsC), and the
 * tag is cleared again.
 *
 * A store that reaches the scratchpad changes SPAD; one that goes to the
 * i-cache changes CODE (or, in tag test mode, TAG: the store values end in
 * 5h, so a tag write shows as valid bits 5h). A load returns the SPAD seed,
 * the CODE seed, a tag, or something else. The RAM arms do the same loads
 * at the buffer itself, for comparison. Each arm prints a line before it
 * runs, so a hang shows which arm caused it.
 */

#include <stdint.h>

#include "common/syscalls/syscalls.h"

struct BccOp {
    uint32_t biu, sr, addr, value, kind;
};
uint32_t spad_op(const struct BccOp *op);

enum { SW, SH, SB, LW, LH, LB };
static const char *const s_kind[] = {"sw", "sh", "sb", "lw", "lh", "lb"};

#define ISC 0x00010000u
#define BIU_DEFAULT 0x0001e988u
#define BIU_TAG_DS 0x0001e98cu
#define BIU_TAG 0x0001e90cu
#define BIU_NODS 0x0001e908u

#define SPAD 0x1f800000u
#define SPAD_K0 0x9f800000u

static volatile uint32_t s_page[1024] __attribute__((aligned(4096)));

#define K1(a) (((uint32_t)(a) & 0x1fffffffu) | 0xa0000000u)

enum { AT_SPAD, AT_SPAD_K0, AT_RAM };
static const char *const s_where[] = {"1f800000", "9f800000", "ram"};

struct Arm {
    uint32_t biu, sr, kind, where;
};

static const uint32_t s_bius[] = {BIU_DEFAULT, BIU_TAG_DS, BIU_TAG, BIU_NODS};
#define NBIUS 4

#define MAXARMS 96
static struct Arm s_arms[MAXARMS];
static unsigned s_narms;

static void addArm(uint32_t biu, uint32_t sr, uint32_t kind, uint32_t where) {
    s_arms[s_narms++] = (struct Arm){biu, sr, kind, where};
}

static uint32_t op(uint32_t biu, uint32_t sr, uint32_t addr, uint32_t value, uint32_t kind) {
    struct BccOp o = {biu, sr, addr, value, kind};
    return spad_op(&o);
}

#define PASSES 3
static uint32_t s_v[PASSES][MAXARMS], s_spad[PASSES][MAXARMS], s_code[PASSES][MAXARMS], s_tag[PASSES][MAXARMS];

/* Seeds, runs and reads back one arm. Called through its KSEG1 address
   with IRQs masked, so no cached fetch refills line 0 between the seeding
   and the readback. */
static __attribute__((noinline)) void runArm(unsigned pass, unsigned i, uint32_t line) {
    volatile uint32_t *spad = (volatile uint32_t *)SPAD;
    const struct Arm *a = &s_arms[i];
    uint32_t spadSeed = 0x5a5a0000u | (pass << 8) | i;
    uint32_t codeSeed = 0xc0de0000u | (pass << 12) | (0x80u + i);
    uint32_t value = 0xaabbcc05u | (i << 4);
    uint32_t addr = a->where == AT_SPAD ? SPAD : a->where == AT_SPAD_K0 ? SPAD_K0 : line;
    op(BIU_TAG, ISC, line, 0, SW);
    op(BIU_NODS, ISC, line, codeSeed, SW);
    *spad = spadSeed;
    s_v[pass][i] = op(a->biu, a->sr, addr, value, a->kind);
    s_spad[pass][i] = *spad;
    s_code[pass][i] = op(BIU_NODS, ISC, line, 0, LW);
    s_tag[pass][i] = op(BIU_TAG, ISC, line, 0, LW);
    op(BIU_TAG, ISC, line, 0, SW);
}

/* Arms listed here are not run: an arm that hangs the console stops the
   program, so a run skips it to reach the arms after it. The default skips
   66 and 67, the scratchpad loads with DS clear, which hang every console
   tried; build with DEFINES=SKIP_ARMS= to run them, or for instance
   DEFINES=SKIP_ARMS=4,7 to skip others. */
#ifndef SKIP_ARMS
#define SKIP_ARMS 66, 67,
#endif
static const int s_skip[] = {-1, SKIP_ARMS};

static int skipped(unsigned i) {
    for (unsigned k = 0; k < sizeof(s_skip) / sizeof(s_skip[0]); k++) {
        if (s_skip[k] == (int)i) return 1;
    }
    return 0;
}

#define MFC0(r)                                                    \
    ({                                                             \
        uint32_t v_;                                               \
        __asm__ __volatile__("mfc0 %0, $" #r "\n nop" : "=r"(v_)); \
        v_;                                                        \
    })

/* The memory control registers (1F801000h-1F801020h, 1F801060h) and the
   COP0 debug and status registers, printed at start. Build with
   DEFINES=FORCE_MEMCTL=a,b,...,j (ten values, 1F801000h..1F801020h then 1F801060h)
   to write them first. */
static void dumpRegs(void) {
#ifdef FORCE_MEMCTL
    static const uint32_t force[10] = {FORCE_MEMCTL};
    for (unsigned k = 0; k < 9; k++) ((volatile uint32_t *)0xbf801000u)[k] = force[k];
    *(volatile uint32_t *)0xbf801060u = force[9];
#endif
    volatile uint32_t *mc = (volatile uint32_t *)0xbf801000u;
    ramsyscall_printf("MEMCTL %08x %08x %08x %08x %08x %08x %08x %08x %08x ramsize=%08x\n", mc[0], mc[1], mc[2], mc[3],
                      mc[4], mc[5], mc[6], mc[7], mc[8], *(volatile uint32_t *)0xbf801060u);
    ramsyscall_printf("COP0 sr=%08x cause=%08x prid=%08x dcic=%08x bpc=%08x bda=%08x bpcm=%08x bdam=%08x\n", MFC0(12),
                      MFC0(13), MFC0(15), MFC0(7), MFC0(3), MFC0(5), MFC0(11), MFC0(9));
}

int main(void) {
    dumpRegs();
    uint32_t line = (uint32_t)&s_page[0];
    void (*run)(unsigned, unsigned, uint32_t) = (void (*)(unsigned, unsigned, uint32_t))K1(runArm);
    /* Isolated arms first, DS set before DS clear; the IsC clear controls
       last, since a scratchpad load with DS clear hangs. */
    for (unsigned b = 0; b < NBIUS; b++) {
        for (uint32_t where = AT_SPAD; where <= AT_SPAD_K0; where++) {
            for (uint32_t kind = SW; kind <= LB; kind++) addArm(s_bius[b], ISC, kind, where);
        }
        for (uint32_t kind = LW; kind <= LB; kind++) addArm(s_bius[b], ISC, kind, AT_RAM);
    }
    for (unsigned b = 0; b < NBIUS; b++) addArm(s_bius[b], 0, SW, AT_SPAD);
    for (unsigned b = 0; b < NBIUS; b++) addArm(s_bius[b], 0, LW, AT_SPAD);
    ramsyscall_printf("SPADISC-START bcc=%08x line=%08x arms=%d\n", *(volatile uint32_t *)0xfffe0130, line, s_narms);
    for (unsigned pass = 0; pass < PASSES; pass++) {
        for (unsigned i = 0; i < s_narms; i++) {
            const struct Arm *a = &s_arms[i];
            if (skipped(i)) {
                ramsyscall_printf("SKIP %d %2d\n", pass, i);
                continue;
            }
            ramsyscall_printf("RUN %d %2d biu=%08x isc=%d %s %s\n", pass, i, a->biu, a->sr ? 1 : 0, s_kind[a->kind],
                              s_where[a->where]);
            enterCriticalSection();
            run(pass, i, line);
            leaveCriticalSection();
            ramsyscall_printf("ARM %d %2d value=%08x v=%08x spad=%08x code=%08x tag=%08x\n", pass, i,
                              0xaabbcc05u | (i << 4), s_v[pass][i], s_spad[pass][i], s_code[pass][i], s_tag[pass][i]);
        }
    }
    ramsyscall_printf("SPADISC-DONE\n");
    while (1) __asm__ __volatile__("");
}
