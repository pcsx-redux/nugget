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

// Code fragments run one at a time through trap.s, which reports the first
// exception a fragment raises. Fragments are opcode arrays, so that the word
// next to a fault is exactly the one asked for, and so that the same words
// can run through any segment.

#pragma once

#include <stdint.h>

#include "common/syscalls/syscalls.h"

struct Trap {
    uint32_t entry, sr, in[4], t0, resume, sp;
    uint32_t count, vector, cause, epc, badv, srAt, tar, dcic, first;
    uint32_t regs[32];
};

void trap_call(struct Trap* t);
extern uint32_t trap_begin[], trap_end[], trap_vector40[8], trap_vector80[4];

enum { V0 = 2, V1 = 3, A0 = 4, A1 = 5, A2 = 6, A3 = 7, T0 = 8, T1 = 9, T9 = 25, FP = 30, RA = 31 };

#define OP_NOP 0u
#define OP_I(op, rs, rt, imm) (((uint32_t)(op) << 26) | ((rs) << 21) | ((rt) << 16) | ((imm) & 0xffffu))
#define OP_ADDIU(rt, rs, imm) OP_I(0x09, rs, rt, imm)
#define OP_ORI(rt, rs, imm) OP_I(0x0d, rs, rt, imm)
#define OP_XORI(rt, rs, imm) OP_I(0x0e, rs, rt, imm)
#define OP_LUI(rt, imm) OP_I(0x0f, 0, rt, imm)
#define OP_LW(rt, imm, rs) OP_I(0x23, rs, rt, imm)
#define OP_SW(rt, imm, rs) OP_I(0x2b, rs, rt, imm)
#define OP_BEQ(rs, rt, words) OP_I(0x04, rs, rt, words)
#define OP_BNE(rs, rt, words) OP_I(0x05, rs, rt, words)
#define OP_ADDU(rd, rs, rt) (((rs) << 21) | ((rt) << 16) | ((rd) << 11) | 0x21u)
#define OP_MOVE(rd, rs) OP_ADDU(rd, rs, 0)
#define OP_J 0x08000000u
#define OP_JR(rs) (((rs) << 21) | 0x08u)
#define OP_JALR(rd, rs) (((rs) << 21) | ((rd) << 11) | 0x09u)
#define OP_SYSCALL 0x0cu
#define OP_BREAK 0x0du
#define OP_COP(n) (0x40080000u | ((n) << 26))
#define OP_MFC0(rt, rd) (0x40000000u | ((rt) << 16) | ((rd) << 11))
#define OP_MTC0(rt, rd) (0x40800000u | ((rt) << 16) | ((rd) << 11))
#define OP_MFC2(rt, rd) (0x48000000u | ((rt) << 16) | ((rd) << 11))
#define OP_CFC2(rt, rd) (0x48400000u | ((rt) << 16) | ((rd) << 11))
#define OP_MTC2(rt, rd) (0x48800000u | ((rt) << 16) | ((rd) << 11))
#define OP_CTC2(rt, rd) (0x48c00000u | ((rt) << 16) | ((rd) << 11))

// 1F801024h, past COM_DELAY: always a bus error
#define BAD_ADDR 0x1f801024u
// misaligned, so that a load from it leaves it in BadVaddr
#define BADV_BEFORE 0x0badbad1u
#define OLD 0xaaaa5555u
#define NEW 0x11112222u

// NONE: ran to its end without an exception. LOST: neither.
enum {
    INT = 0,
    ADEL = 4,
    ADES = 5,
    IBE = 6,
    DBE = 7,
    SYS = 8,
    BP = 9,
    RI = 10,
    CPU = 11,
    OV = 12,
    NONE = 0x100,
    LOST = 0x200
};
enum { DCIC_DE = 1 << 23, DCIC_PCE = 1 << 24, DCIC_TE = 1 << 28, DCIC_KD = 1 << 29, DCIC_UD = 1 << 30 };
#define DCIC_TR (1u << 31)

enum { KUSEG = 0, KSEG0 = 0x80000000, KSEG1 = 0xa0000000 };
#define ALIAS(p, seg) (((uint32_t)(p) & 0x1fffffffu) | (uint32_t)(seg))

#define FRAG_WORDS 64
static uint32_t s_page[2048] __attribute__((aligned(4096)));
static uint32_t* s_code;
static struct Trap s_trap;
static uint32_t s_warmA0;

// What two exceptions right before every pass leave in cop0: a misaligned load
// from `badv`, then an opcode of coprocessor `ce` (1 to 3) with its CU bit
// clear, in the delay slot of a taken branch if `bd` is set. s_beforeBad is set
// if cop0 did not hold these values, so what a test reads is never left over.
static struct {
    uint32_t ce, bd, badv;
} s_before;
static uint32_t s_beforeCode[12];
static struct Trap s_beforeTrap;
static unsigned s_beforeBad;

static __attribute__((noinline)) void trapRun(uint32_t entry, unsigned passes);

// Whether two pieces of code of up to 400h bytes can share an i-cache line.
static int cacheOverlap(uint32_t a, uint32_t b) {
    unsigned d = (a - b) & 0xfff;
    return d < 0x400 || d > 0xc00;
}

// Picks a place for the fragments that shares no i-cache line with the code
// that runs between two passes, so that the second pass
// finds the whole fragment cached.
static void fragInit(void) {
    unsigned offset = 0x100;
    while (offset < 0xc00 && (cacheOverlap(offset, (uint32_t)trap_begin) || cacheOverlap(offset, (uint32_t)trapRun)))
        offset += 0x10;
    s_code = s_page + offset / 4;
}

static uint32_t srGet(void) {
    uint32_t sr;
    __asm__ volatile("mfc0 %0, $12\nnop" : "=r"(sr));
    return sr;
}
static void srSet(uint32_t sr) { __asm__ volatile("mtc0 %0, $12\nnop\nnop" : : "r"(sr)); }

static void fragLoad(const uint32_t* ops, unsigned n) {
    volatile uint32_t* dst = (volatile uint32_t*)ALIAS(s_code, KSEG1);
    for (unsigned i = 0; i < FRAG_WORDS; i++) dst[i] = i < n ? ops[i] : OP_NOP;
}

// Runs the code at entry `passes` times and keeps what the last pass left in
// s_trap. Interrupts are masked and both vectors are ours meanwhile. The
// i-cache is flushed once, before the first pass. With s_warmA0 set, every pass
// but the last gets it as a0, so that a fragment can be cached to its end by
// running it on an address that does not fault.
static __attribute__((noinline)) void trapRun(uint32_t entry, unsigned passes) {
    volatile uint32_t* vec = (volatile uint32_t*)0xa0000040u;
    uint32_t saved[24], dbg[5], old = srGet();
    srSet(old & ~0x0000ff01u);
    __asm__ volatile("mfc0 %0, $3\nnop\nmfc0 %1, $5\nnop\nmfc0 %2, $7\nnop\nmfc0 %3, $9\nnop\nmfc0 %4, $11\nnop"
                     : "=&r"(dbg[0]), "=&r"(dbg[1]), "=&r"(dbg[2]), "=&r"(dbg[3]), "=&r"(dbg[4]));
    __asm__ volatile("mtc0 $0, $7\nnop\nnop");
    for (unsigned i = 0; i < 24; i++) saved[i] = vec[i];
    for (unsigned i = 0; i < 8; i++) vec[i] = trap_vector40[i];
    for (unsigned i = 0; i < 4; i++) vec[16 + i] = trap_vector80[i];
    syscall_flushCache();
    s_trap.entry = entry;
    const uint32_t a0 = s_trap.in[0];
    // uncached, so it takes nothing out of the i-cache
    volatile uint32_t* before = (volatile uint32_t*)ALIAS(s_beforeCode, KSEG1);
    for (unsigned i = 0; i < 12; i++) before[i] = OP_NOP;
    before[0] = OP_LW(V0, 0, A0);
    before[2] = before[8] = OP_JR(RA);
    if (s_before.bd) before[4] = OP_BEQ(0, 0, 2);
    before[5] = OP_COP(s_before.ce);
    s_beforeTrap.sr = s_trap.sr & 0x1fffffffu;
    s_beforeTrap.in[0] = s_before.badv;
    s_beforeBad = 0;
    while (passes--) {
        s_beforeTrap.entry = (uint32_t)before;
        trap_call(&s_beforeTrap);
        if (!s_beforeTrap.count || (s_beforeTrap.cause & 0x7c) != ADEL << 2) s_beforeBad = 1;
        s_beforeTrap.entry = (uint32_t)(before + 4);
        trap_call(&s_beforeTrap);
        if (!s_beforeTrap.count || s_beforeTrap.badv != s_before.badv ||
            (s_beforeTrap.cause & 0xb000007cu) != ((s_before.bd << 31) | (s_before.ce << 28) | (CPU << 2)))
            s_beforeBad = 1;
        s_trap.in[0] = passes && s_warmA0 ? s_warmA0 : a0;
        trap_call(&s_trap);
    }
    s_warmA0 = 0;
    for (unsigned i = 0; i < 24; i++) vec[i] = saved[i];
    syscall_flushCache();
    __asm__ volatile("mtc0 $0, $7\nnop\nmtc0 %0, $3\nmtc0 %1, $5\nmtc0 %3, $9\nmtc0 %4, $11\nnop\nmtc0 %2, $7\nnop"
                     :
                     : "r"(dbg[0]), "r"(dbg[1]), "r"(dbg[2]), "r"(dbg[3]), "r"(dbg[4]));
    srSet(old);
}

static void trapClear(void) {
    uint8_t* p = (uint8_t*)&s_trap;
    for (unsigned i = 0; i < sizeof(s_trap); i++) p[i] = 0;
    s_before.ce = 1;
    s_before.bd = 1;
    s_before.badv = BADV_BEFORE;
    // interrupts off, kernel mode, cop0 and cop2 usable
    s_trap.sr = (srGet() & ~0x2000ff3fu) | 0x50000000u;
}

static unsigned excCode(void) { return (s_trap.cause >> 2) & 0x1f; }
static unsigned causeCE(void) { return (s_trap.cause >> 28) & 3; }
