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

#include <stdint.h>

#include "common/syscalls/syscalls.h"

#define T2_MODE (*(volatile uint32_t *)0xbf801124)
#define DELAY_REGS ((volatile uint32_t *)0xbf801010)
#define BCC (*(volatile uint32_t *)0xfffe0130)
#define DRAM_CTRL (*(volatile uint32_t *)0xbf801060)

struct Case {
    const char *name;
    const uint32_t *body;
    uint32_t words;
    uint8_t reps, mode, rom, off;
    uint32_t expected;  // median lo measured on five consoles
    uint8_t stable;     // all five agreed; only these are asserted
};
extern const struct Case g_cases[];
extern const uint32_t g_caseCount;
void flushCache(void);

static uint32_t s_code[2048] __attribute__((aligned(4096)));
static uint32_t s_data[1024] __attribute__((aligned(4096)));
static uint32_t s_rom[4];
// BIOS ROM, SPU, CD-ROM, EXP2 and COM, as they were when the expected values were measured.
static const uint32_t c_delays[5] = {0x0013243f, 0x200931e1, 0x00020843, 0x00080777, 0x00031125};

#define KSEG1(p) ((uint32_t)(p) | 0xa0000000)

static uint32_t *build(const struct Case *c) {
    uint32_t *p = (uint32_t *)KSEG1(s_code);
    uint32_t *start = p + c->off;
    for (unsigned i = 0; i < 4; i++) *p++ = 0;
    p = start;
    *p++ = 0x240f0000 | (c->mode == 0); /* addiu t7,zero,passes-1 */
    uint32_t *loop = p;
    *p++ = 0x8cc30120; /* lw v1,0x120(a2) */
    for (unsigned i = 0; i < 10; i++) *p++ = 0;
    for (unsigned r = 0; r < c->reps; r++) {
        for (unsigned i = 0; i < c->words; i++) *p++ = c->body[i];
    }
    for (unsigned i = 0; i < 8; i++) *p++ = 0;
    *p++ = 0x8cc20120; /* lw v0,0x120(a2) */
    *p++ = 0;
    *p++ = 0x00431023;                                       /* subu v0,v0,v1 */
    *p = 0x15e00000 | ((uint32_t)(loop - (p + 1)) & 0xffff); /* bne t7,zero,loop */
    p++;
    *p++ = 0x25efffff; /* addiu t7,t7,-1 */
    if (c->mode == 3) {
        /* The body wrote over lines of the i-cache: flush before going back to cached code. */
        const uint32_t flush = KSEG1(flushCache);
        *p++ = 0x3c0c0000 | (flush >> 16);    /* lui t4,flush */
        *p++ = 0x358c0000 | (flush & 0xffff); /* ori t4,t4,flush */
        *p++ = 0x3042ffff;                    /* andi v0,v0,0xffff */
        *p++ = 0x01800008;                    /* jr t4 */
        *p++ = 0x0240f821;                    /* move ra,s2 */
        return start;
    }
    *p++ = 0x02400008; /* jr s2 */
    *p++ = 0x3042ffff; /* andi v0,v0,0xffff */
    return start;
}

static uint32_t call(uint32_t fn, uint32_t rom, uint32_t skew) {
    register uint32_t v0 __asm__("v0") = skew;
    register uint32_t a0 __asm__("a0") = (uint32_t)s_data;
    register uint32_t a1 __asm__("a1") = 0x1f800000;
    register uint32_t a2 __asm__("a2") = 0xbf801000;
    register uint32_t a3 __asm__("a3") = 0xbfc00000;
    register uint32_t t5 __asm__("t5") = rom;
    register uint32_t t6 __asm__("t6") = rom & ~0x20000000;
    register uint32_t t8 __asm__("t8") = KSEG1(s_data);
    register uint32_t t9 __asm__("t9") = 0x1f801000;
    register uint32_t t0 __asm__("t0") = 0;
    register uint32_t t3 __asm__("t3") = 1;
    register uint32_t s0 __asm__("s0") = fn;
    /* The spin moves the start against DRAM refresh and lets the queue drain. */
    __asm__ volatile(
        ".set push\n.set noreorder\n"
        "la $18, 2f\n"
        "1: bnez $2, 1b\naddiu $2, $2, -1\n"
        "jr %[fn]\nnop\n2:\n.set pop\n"
        : "+r"(v0), "+r"(t0), "+r"(t3), "+r"(t5), "+r"(t6)
        : [fn] "r"(s0), "r"(a0), "r"(a1), "r"(a2), "r"(a3), "r"(t8), "r"(t9)
        : "ra", "s2", "v1", "t1", "t2", "t4", "t7", "at", "hi", "lo", "memory");
    return v0;
}

static uint32_t irqDisable(void) {
    uint32_t sr;
    __asm__ volatile("mfc0 %0, $12; nop" : "=r"(sr));
    uint32_t n = (sr & ~0x401u) | 0x40000000;
    __asm__ volatile("mtc0 %0, $12; nop; nop; nop" : : "r"(n));
    return sr;
}
static void irqRestore(uint32_t sr) { __asm__ volatile("mtc0 %0, $12; nop; nop; nop" : : "r"(sr)); }

static void findRom(void) {
    const uint32_t *rom = (const uint32_t *)0xbfc00000;
    for (unsigned i = 0x40; i < 0x4000; i++) {
        if (rom[i] == 0x03e00008 && rom[i + 1] == 0 && !s_rom[i & 3]) s_rom[i & 3] = (uint32_t)&rom[i];
    }
}

int main(void) {
    findRom();
    ramsyscall_printf("BUSTIMING-START bcc=%08x dram=%08x rom=%08x,%08x,%08x,%08x\n", BCC, DRAM_CTRL, s_rom[0],
                      s_rom[1], s_rom[2], s_rom[3]);
    uint32_t delays[5];
    uint32_t sr = irqDisable();
    for (unsigned i = 0; i < 5; i++) delays[i] = DELAY_REGS[i];
    for (unsigned i = 0; i < 5; i++) DELAY_REGS[i] = c_delays[i];
    irqRestore(sr);
    ramsyscall_printf("DELAYS %08x %08x %08x %08x %08x\n", delays[0], delays[1], delays[2], delays[3], delays[4]);
    unsigned bad = 0, stable = 0;
    for (unsigned n = 0; n < g_caseCount; n++) {
        const struct Case *c = &g_cases[n];
        if (c->stable) stable++;
        if (c->rom && !s_rom[c->rom - 1]) {
            ramsyscall_printf("T %s none\n", c->name);
            bad += c->stable;
            continue;
        }
        uint32_t fn = (uint32_t)build(c);
        if (c->mode < 2) fn = (fn & 0x1fffffff) | 0x80000000;
        uint32_t lo = 0xffffffff, hi = 0, first = 0, nlo = 0;
        sr = irqDisable();
        T2_MODE = 0;
        flushCache();
        for (unsigned i = 0; i < 16; i++) {
            if (c->mode == 1) flushCache();
            uint32_t t = call(fn, c->rom ? s_rom[c->rom - 1] : 0, 64 + i * 19);
            if (i == 0) first = t;
            if (t < lo) {
                lo = t;
                nlo = 0;
            }
            if (t == lo) nlo++;
            if (t > hi) hi = t;
        }
        irqRestore(sr);
        ramsyscall_printf("T %s %d %d %d %d\n", c->name, (int)lo, (int)nlo, (int)hi, (int)first);
        /* Some cases read a few cycles off from one run to the next on one console, the long ones more. */
        int d = (int)lo - (int)c->expected;
        if (d < 0) d = -d;
        if (c->stable && d > 4 + (int)c->expected / 200) {
            bad++;
            ramsyscall_printf("MISMATCH %s: got %d, expected %d\n", c->name, (int)lo, (int)c->expected);
        }
    }
    sr = irqDisable();
    for (unsigned i = 0; i < 5; i++) DELAY_REGS[i] = delays[i];
    irqRestore(sr);
    ramsyscall_printf("BUSTIMING-DONE %d mismatches of %d stable cases\n", bad, stable);
    return bad ? 1 : 0;
}
