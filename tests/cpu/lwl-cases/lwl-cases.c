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
 * Every addr&3 case of LWL, LWR, SWL and SWR, on main RAM and on the
 * scratchpad. Word 0 holds 44332211h (bytes 11 22 33 44 at +0..+3), word 1
 * 88776655h, word 2 0F1E2D3Ch. Loads start from rt = AABBCCDDh and read rt
 * one slot after the load; stores write AABBCCDDh and print words 0 and 1.
 * PAIR runs lwl 3+k / lwr k with no slot between (and the reverse order),
 * ND reads rt in the slot right after the second load, LW* runs a lw of
 * word 2 immediately followed by a lwl/lwr of the same register.
 */

#include <stdint.h>

#include "common/syscalls/syscalls.h"

typedef uint32_t (*ld_fn)(volatile uint32_t *, uint32_t);
typedef void (*st_fn)(volatile uint32_t *, uint32_t);

#define DECL_LD(n) uint32_t n(volatile uint32_t *, uint32_t);
#define DECL_ST(n) void n(volatile uint32_t *, uint32_t);
DECL_LD(ld_lwl0)
DECL_LD(ld_lwl1)
DECL_LD(ld_lwl2)
DECL_LD(ld_lwl3)
DECL_LD(ld_lwr0)
DECL_LD(ld_lwr1)
DECL_LD(ld_lwr2) DECL_LD(ld_lwr3) DECL_ST(st_swl0) DECL_ST(st_swl1) DECL_ST(st_swl2) DECL_ST(st_swl3) DECL_ST(st_swr0)
    DECL_ST(st_swr1) DECL_ST(st_swr2) DECL_ST(st_swr3) DECL_LD(pair_lr0) DECL_LD(pair_lr1) DECL_LD(pair_lr2)
        DECL_LD(pair_lr3) DECL_LD(pair_rl0) DECL_LD(pair_rl1) DECL_LD(pair_rl2) DECL_LD(pair_rl3) DECL_LD(pair_nd0)
            DECL_LD(pair_nd1) DECL_LD(pair_nd2) DECL_LD(pair_nd3) DECL_LD(lw_lwl1) DECL_LD(lw_lwr1) DECL_LD(lw_lwl2)
                DECL_LD(lw_lwr2)

                    static const ld_fn s_lwl[4] = {ld_lwl0, ld_lwl1, ld_lwl2, ld_lwl3};
static const ld_fn s_lwr[4] = {ld_lwr0, ld_lwr1, ld_lwr2, ld_lwr3};
static const st_fn s_swl[4] = {st_swl0, st_swl1, st_swl2, st_swl3};
static const st_fn s_swr[4] = {st_swr0, st_swr1, st_swr2, st_swr3};
static const ld_fn s_plr[4] = {pair_lr0, pair_lr1, pair_lr2, pair_lr3};
static const ld_fn s_prl[4] = {pair_rl0, pair_rl1, pair_rl2, pair_rl3};
static const ld_fn s_pnd[4] = {pair_nd0, pair_nd1, pair_nd2, pair_nd3};

#define INIT 0xaabbccddu

static volatile uint32_t s_ram[4] __attribute__((aligned(16)));

static void fill(volatile uint32_t *b) {
    b[0] = 0x44332211u;
    b[1] = 0x88776655u;
    b[2] = 0x0f1e2d3cu;
    b[3] = 0;
}

static void sweep(const char *where, volatile uint32_t *b) {
    for (int k = 0; k < 4; k++) {
        fill(b);
        ramsyscall_printf("%s LWL k=%d rt=%08x\n", where, k, s_lwl[k](b, INIT));
        fill(b);
        ramsyscall_printf("%s LWR k=%d rt=%08x\n", where, k, s_lwr[k](b, INIT));
    }
    for (int k = 0; k < 4; k++) {
        fill(b);
        s_swl[k](b, INIT);
        ramsyscall_printf("%s SWL k=%d w0=%08x w1=%08x\n", where, k, b[0], b[1]);
        fill(b);
        s_swr[k](b, INIT);
        ramsyscall_printf("%s SWR k=%d w0=%08x w1=%08x\n", where, k, b[0], b[1]);
    }
    for (int k = 0; k < 4; k++) {
        fill(b);
        uint32_t lr = s_plr[k](b, INIT);
        uint32_t rl = s_prl[k](b, INIT);
        uint32_t nd = s_pnd[k](b, INIT);
        ramsyscall_printf("%s PAIR k=%d lr=%08x rl=%08x nd=%08x\n", where, k, lr, rl, nd);
    }
    fill(b);
    ramsyscall_printf("%s LWLWL k=1 rt=%08x\n", where, lw_lwl1(b, INIT));
    ramsyscall_printf("%s LWLWR k=1 rt=%08x\n", where, lw_lwr1(b, INIT));
    ramsyscall_printf("%s LWLWL k=2 rt=%08x\n", where, lw_lwl2(b, INIT));
    ramsyscall_printf("%s LWLWR k=2 rt=%08x\n", where, lw_lwr2(b, INIT));
}

int main(void) {
    ramsyscall_printf("LWLCASES-START\n");
    sweep("RAM", s_ram);
    sweep("SPAD", (volatile uint32_t *)0x1f800100);
    ramsyscall_printf("LWLCASES-DONE\n");
    while (1);
}
