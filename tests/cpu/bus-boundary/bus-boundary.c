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
 * What a CPU word load or store does at the edges of the memory map, IsC
 * clear: the scratchpad's 1KB edge, the RAM window edge under the RAM_SIZE
 * (1F801060h) the BIOS leaves and under every documented bank setting, the
 * gaps in 1F801000h-1F803FFFh, EXP1/EXP3 under the boot EXP configuration,
 * and the end of the BIOS ROM.
 *
 * Each arm is one access made by bus_op (probe.s) from uncached code with
 * IRQs masked and the 80000080h vector pointed at bus_handler, so a bus
 * error is recorded (Cause, EPC, BadVaddr, count) and the access skipped.
 * The KSEG1 address of the access instruction is printed beside EPC.
 *
 * Witness words are seeded before an arm and read back after it, so a
 * mirror shows which physical word a load read and where a store landed:
 *   spad  1F800000h = 5ADF0000h, 1F8003FCh = 5ADF03FCh
 *   ram   physical 0 = 52000000h|arm, physical 1FFFFCh = 53000000h|arm
 *   rsz   physical P = 50000000h|arm, P+100000h = 51000000h|arm, where P
 *         is a word in this program's BSS (below 1MB)
 * Originals are restored after each arm. Stores write 57000000h|arm.
 *
 * RAM_SIZE arms write (boot value & ~F00h) | setting << 8 for the access
 * only, keeping bit 3 (/CAS wiring) and everything else as the BIOS left
 * it, then put the boot value back.
 *
 * Arms run from the least to the most likely to hang. Each prints a RUN
 * line first, so a hang names its arm. DEFINES=FIRST_ARM=n resumes after a
 * hang; DEFINES=SKIP_ARMS=a,b skips arms.
 */

#include <stdint.h>
#include <stdlib.h>

#include "common/syscalls/syscalls.h"

struct BusOp {
    uint32_t addr, value, kind, ramsize, v, cause, epc, badv, count, pc, rsDuring, rsBefore;
};
void bus_op(struct BusOp *op);
void bus_handler(void);

enum { SW, LW };
enum { W_NONE, W_SPAD, W_RAM, W_RSZ };
static const char *const s_wname[] = {"-", "spad", "ram", "rsz"};

#define K1(a) (((uint32_t)(a) & 0x1fffffffu) | 0xa0000000u)
#define NORSZ 0xffffffffu

static volatile uint32_t s_p[4] __attribute__((aligned(16)));

struct Arm {
    const char *grp;
    uint32_t addr;
    uint8_t kind, witness;
    int16_t rsz; /* -1 or bits 11-8 */
};

#define MAXARMS 200
static struct Arm s_arms[MAXARMS];
static unsigned s_narms;

static void add(const char *grp, uint32_t addr, int kind, int witness, int rsz) {
    s_arms[s_narms++] = (struct Arm){grp, addr, kind, witness, rsz};
}

struct Result {
    struct BusOp op;
    uint32_t w0, w1;
};
static struct Result s_res;
static uint32_t s_stub[4];
static uint32_t s_ramSizeBoot;

static void witnessAddrs(int w, volatile uint32_t **a, volatile uint32_t **b) {
    switch (w) {
        case W_SPAD:
            *a = (volatile uint32_t *)0x1f800000u;
            *b = (volatile uint32_t *)0x1f8003fcu;
            break;
        case W_RAM:
            *a = (volatile uint32_t *)0xa0000000u;
            *b = (volatile uint32_t *)0xa01ffffcu;
            break;
        case W_RSZ:
            *a = (volatile uint32_t *)K1(&s_p[0]);
            *b = (volatile uint32_t *)(K1(&s_p[0]) + 0x100000u);
            break;
        default:
            *a = *b = 0;
    }
}

static uint32_t seed0(int w, unsigned i) {
    return w == W_SPAD ? 0x5adf0000u : w == W_RAM ? 0x52000000u | i : 0x50000000u | i;
}
static uint32_t seed1(int w, unsigned i) {
    return w == W_SPAD ? 0x5adf03fcu : w == W_RAM ? 0x53000000u | i : 0x51000000u | i;
}

/* Called through its KSEG1 address with IRQs masked. */
static __attribute__((noinline)) void runArm(unsigned i) {
    const struct Arm *a = &s_arms[i];
    volatile uint32_t *vec = (volatile uint32_t *)0xa0000080u;
    volatile uint32_t *wa, *wb;
    uint32_t saved[4], oa = 0, ob = 0;
    witnessAddrs(a->witness, &wa, &wb);
    if (wa) {
        oa = *wa;
        ob = *wb;
        *wa = seed0(a->witness, i);
        *wb = seed1(a->witness, i);
    }
    for (unsigned k = 0; k < 4; k++) {
        saved[k] = vec[k];
        vec[k] = s_stub[k];
    }
    /* Static, not on the stack: the stack sits near 801FFFxxh, which the
       1MB bank settings unmap, and bus_op stores into this struct while the
       setting is in force. */
    static struct BusOp o;
    o = (struct BusOp){a->addr, 0x57000000u | i,
                       a->kind, a->rsz < 0 ? NORSZ : ((s_ramSizeBoot & ~0xf00u) | ((uint32_t)a->rsz << 8)),
                       0,       0,
                       0,       0,
                       0,       0,
                       0,       0};
    bus_op(&o);
    for (unsigned k = 0; k < 4; k++) vec[k] = saved[k];
    s_res.op = o;
    s_res.w0 = s_res.w1 = 0;
    if (wa) {
        s_res.w0 = *wa;
        s_res.w1 = *wb;
        *wa = oa;
        *wb = ob;
    }
}

#ifndef SKIP_ARMS
#define SKIP_ARMS
#endif
#ifndef FIRST_ARM
#define FIRST_ARM 0
#endif
static const int s_skip[] = {-1, SKIP_ARMS};

static int skipped(unsigned i) {
    if ((int)i < FIRST_ARM) return 1;
    for (unsigned k = 0; k < sizeof(s_skip) / sizeof(s_skip[0]); k++) {
        if (s_skip[k] == (int)i) return 1;
    }
    return 0;
}

static void buildArms(void) {
    /* A: scratchpad edge. 1F8003FCh is the in-range control. */
    add("spad", 0x1f8003fcu, LW, W_SPAD, -1);
    add("spad", 0x1f800400u, LW, W_SPAD, -1);
    add("spad", 0x9f800400u, LW, W_SPAD, -1);
    add("spad", 0x1f800800u, LW, W_SPAD, -1);
    add("spad", 0x1f800ffcu, LW, W_SPAD, -1);
    add("spad", 0x1f800400u, SW, W_SPAD, -1);
    add("spad", 0x1f800ffcu, SW, W_SPAD, -1);
    add("spad", 0xbf800000u, LW, W_SPAD, -1);
    add("spad", 0xbf800400u, LW, W_SPAD, -1);

    /* B3: 1F801000h-1F803FFFh gaps (1F801C00h is SPU voice 0, a control). */
    static const uint32_t io[] = {0x1f801024u, 0x1f801064u, 0x1f801130u, 0x1f801200u, 0x1f801830u,
                                  0x1f801a00u, 0x1f801c00u, 0x1f801e80u, 0x1f801ffcu, 0x1f802000u,
                                  0x1f802080u, 0x1f802100u, 0x1f802ffcu, 0x1f803000u, 0x1f803ffcu};
    for (unsigned k = 0; k < sizeof(io) / sizeof(io[0]); k++) add("io", io[k], LW, W_NONE, -1);
    add("io", 0x1f801200u, SW, W_NONE, -1);
    add("io", 0x1f801a00u, SW, W_NONE, -1);
    add("io", 0x1f803000u, SW, W_NONE, -1);

    /* B5: BIOS ROM end. 1FC7FFFCh is the in-range control. */
    add("rom", 0x1fc7fffcu, LW, W_NONE, -1);
    add("rom", 0x1fc80000u, LW, W_NONE, -1);
    add("rom", 0x1fd00000u, LW, W_NONE, -1);
    add("rom", 0x1fc80000u, SW, W_NONE, -1);

    /* B1: RAM edge under the boot RAM_SIZE, KUSEG / KSEG0 / KSEG1. */
    static const uint32_t seg[] = {0x00000000u, 0x80000000u, 0xa0000000u};
    static const uint32_t ram[] = {0x001ffffcu, 0x00200000u, 0x007ffffcu, 0x00800000u};
    for (unsigned s = 0; s < 3; s++) {
        for (unsigned k = 0; k < 4; k++) add("ram", seg[s] | ram[k], LW, W_RAM, -1);
        for (unsigned k = 0; k < 4; k++) add("ram", seg[s] | ram[k], SW, W_RAM, -1);
    }

    /* B4: EXP1 and EXP3, loads only (a cart may sit on EXP1). */
    add("exp", 0x1f000000u, LW, W_NONE, -1);
    add("exp", 0x1f07fffcu, LW, W_NONE, -1);
    add("exp", 0x1f080000u, LW, W_NONE, -1);
    add("exp", 0x1f7ffffcu, LW, W_NONE, -1);
    add("exp", 0x1fa00000u, LW, W_NONE, -1);
    add("exp", 0x1fa7fffcu, LW, W_NONE, -1);

    /* B2: each documented bank setting (bits 11-8), boot value first as the
       control, 1MB settings last. Loads at P + k MB, then one store at the
       first address past the /RAS0 bank. */
    static const int rs[] = {0xb, 0x8, 0x3, 0x7, 0xc, 0xf, 0x0, 0x4};
    static const unsigned mb[] = {0, 1, 2, 3, 4, 6, 8, 12};
    uint32_t p = (uint32_t)&s_p[0] & 0x1fffffffu;
    for (unsigned r = 0; r < 8; r++) {
        unsigned ras0 = 1u << ((((rs[r] >> 1) & 1) << 1) | ((rs[r] >> 3) & 1));
        for (unsigned k = 0; k < 8; k++) add("rsz", p + mb[k] * 0x100000u, LW, W_RSZ, rs[r]);
        add("rsz", p + ras0 * 0x100000u, SW, W_RSZ, rs[r]);
    }
}

int main(void) {
    void (*run)(unsigned) = (void (*)(unsigned))K1(runArm);
    uint32_t h = K1(bus_handler);
    s_stub[0] = 0x3c1a0000u | ((h + 0x8000u) >> 16); /* lui k0, %hi */
    s_stub[1] = 0x275a0000u | (h & 0xffffu);         /* addiu k0, k0, %lo */
    s_stub[2] = 0x03400008u;                         /* jr k0 */
    s_stub[3] = 0;
    s_ramSizeBoot = *(volatile uint32_t *)0xbf801060u;
    buildArms();

    uint32_t prid, sr;
    __asm__ volatile("mfc0 %0, $15\nnop\nmfc0 %1, $12\nnop" : "=r"(prid), "=r"(sr));
    ramsyscall_printf("BUSB-START arms=%d bcc=%08x ramsize=%08x prid=%08x sr=%08x p=%08x handler=%08x\n", s_narms,
                      *(volatile uint32_t *)0xfffe0130u, s_ramSizeBoot, prid, sr, (uint32_t)&s_p[0], h);
    ramsyscall_printf("BUSB-MEMCTRL");
    for (unsigned k = 0; k < 9; k++) ramsyscall_printf(" %08x", ((volatile uint32_t *)0xbf801000u)[k]);
    ramsyscall_printf("\n");

    for (unsigned i = 0; i < s_narms; i++) {
        const struct Arm *a = &s_arms[i];
        if (skipped(i)) {
            ramsyscall_printf("SKIP %3d\n", i);
            continue;
        }
        ramsyscall_printf("RUN %3d %s %s %08x rsz=%d w=%s\n", i, a->grp, a->kind == SW ? "sw" : "lw", a->addr, a->rsz,
                          s_wname[a->witness]);
        enterCriticalSection();
        run(i);
        leaveCriticalSection();
        const struct BusOp *o = &s_res.op;
        ramsyscall_printf("ARM %3d %s %08x v=%08x exc=%d cause=%08x epc=%08x pc=%08x d=%d badv=%08x rs=%08x/%08x", i,
                          a->kind == SW ? "sw" : "lw", a->addr, a->kind == SW ? o->value : o->v, o->count, o->cause,
                          o->epc, o->pc, o->count ? (int)(o->epc - o->pc) : 0, o->badv, o->rsDuring, o->rsBefore);
        if (a->witness != W_NONE) ramsyscall_printf(" w0=%08x w1=%08x", s_res.w0, s_res.w1);
        ramsyscall_printf("\n");
    }
    ramsyscall_printf("BUSB-DONE\n");
    exit(0);
}
