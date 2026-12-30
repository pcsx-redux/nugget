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
 * What an access to an address with no responder does while COP0 SR.IsC is
 * set: does it still raise a bus error, or go to the i-cache?
 *
 * Each address without a responder is first accessed with IsC clear, so the arm shows whether
 * it raises DBE at all. Then each is accessed with IsC set under several
 * BCC (FFFE0130h) values. The 80000080h vector is pointed at bus_handler
 * (probe.s) for the duration of an arm, so an exception is recorded
 * (Cause, EPC, BadVaddr, count) and the access is skipped.
 *
 * Before each arm every i-cache code word is seeded with a distinct value,
 * CD000000h | arm << 12 | word index, written in code mode (BCC 0001E908h,
 * IsC) through a page-aligned buffer, and every tag gets valid bits equal
 * to its line number's low nibble (tag test mode, BCC 0001E90Ch, IsC).
 * Line 8 holds the vector stub instead, with a valid tag for page 0, so a
 * vector fetch gets the stub whether it reads the cache or RAM. After the
 * arm every code word and tag is read back; the first four that differ
 * from the seeds are printed with the count. A load that returns a seed
 * names the word it read, which shows how the address was decoded.
 *
 * Each arm prints a line before it runs, so a hang shows which arm caused
 * it. Build with DEFINES=SKIP_ARMS=n,m to skip arms.
 */

#include <stdint.h>

#include "common/syscalls/syscalls.h"

struct BusOp {
    uint32_t biu, sr, addr, value, kind, v, cause, epc, badv, count;
};
void bus_op(struct BusOp *op);
void bus_handler(void);

enum { SW, SH, SB, LW, LH, LB };
static const char *const s_kind[] = {"sw", "sh", "sb", "lw", "lh", "lb"};

#define ISC 0x00010000u
#define BIU_DEFAULT 0x0001e988u
#define BIU_TAG_DS 0x0001e98cu
#define BIU_TAG 0x0001e90cu
#define BIU_NODS 0x0001e908u
#define BIU_NOIS1 0x0001e188u

#define K1(a) (((uint32_t)(a) & 0x1fffffffu) | 0xa0000000u)

static volatile uint32_t s_page[1024] __attribute__((aligned(4096)));

struct Target {
    const char *name;
    uint32_t addr;
    int loadsOnly;
};

/* Word-aligned, and each on its own i-cache line, none of them line 0 or
   line 8. */
static const struct Target s_targets[] = {
    {"io-gap", 0x1f801404u, 0},
    {"past-spad", 0x1f800414u, 0},
    {"kuseg-512m", 0x20000428u, 0},
    {"kseg2", 0xc000043cu, 0},
    {"past-ram", 0x00800440u, 0},
    {"exp1", 0x1f000454u, 1},
    {"kseg2-fffe", 0xfffe0464u, 1},
    {"ram", 0, 0},
    {"ram-kuseg", 0, 0},
};
#define NTARGETS (sizeof(s_targets) / sizeof(s_targets[0]))
#define T_RAM (NTARGETS - 2)
#define T_RAM_KUSEG (NTARGETS - 1)

struct Arm {
    uint32_t biu, sr, kind, target;
};

#define MAXARMS 220
static struct Arm s_arms[MAXARMS];
static unsigned s_narms;

static void addArm(uint32_t biu, uint32_t sr, uint32_t kind, uint32_t target) {
    s_arms[s_narms++] = (struct Arm){biu, sr, kind, target};
}

static uint32_t op(uint32_t biu, uint32_t sr, uint32_t addr, uint32_t value, uint32_t kind) {
    struct BusOp o = {biu, sr, addr, value, kind, 0, 0, 0, 0, 0};
    bus_op(&o);
    return o.v;
}

#define MAXDIFF 4
struct Result {
    struct BusOp op;
    unsigned ncode, ntag;
    uint32_t codeIdx[MAXDIFF], codeVal[MAXDIFF], tagIdx[MAXDIFF], tagVal[MAXDIFF];
};
static struct Result s_res;
static uint32_t s_stub[4];

static uint32_t codeSeed(unsigned arm, unsigned w) { return 0xcd000000u | (arm << 12) | w; }

static uint32_t targetAddr(uint32_t t, uint32_t line) {
    if (t == T_RAM) return line + 0x470u;
    if (t == T_RAM_KUSEG) return (line & 0x1fffffffu) + 0x478u;
    return s_targets[t].addr;
}

/* Seeds the cache, runs one arm with the vector pointed at bus_handler,
   reads the cache back, restores the vector. Called through its KSEG1
   address with IRQs masked, so nothing cached runs in between. */
static __attribute__((noinline)) void runArm(unsigned i, uint32_t line) {
    const struct Arm *a = &s_arms[i];
    volatile uint32_t *vec = (volatile uint32_t *)0xa0000080u;
    uint32_t saved[4];
    for (unsigned k = 0; k < 4; k++) {
        saved[k] = vec[k];
        vec[k] = s_stub[k];
    }
    for (unsigned l = 0; l < 256; l++) {
        if (l == 8) continue;
        op(BIU_TAG, ISC, line + l * 16, l & 0xf, SW);
        for (unsigned w = 0; w < 4; w++) op(BIU_NODS, ISC, line + l * 16 + w * 4, codeSeed(i, l * 4 + w), SW);
    }
    op(BIU_TAG, ISC, 0x80000080u, 0xf, SW);
    for (unsigned w = 0; w < 4; w++) op(BIU_NODS, ISC, 0x80000080u + w * 4, s_stub[w], SW);

    struct BusOp o = {a->biu, a->sr, targetAddr(a->target, line), 0xaabbcc05u | (i << 4), a->kind, 0, 0, 0, 0, 0};
    bus_op(&o);
    s_res.op = o;

    s_res.ncode = s_res.ntag = 0;
    for (unsigned l = 0; l < 256; l++) {
        if (l == 8) continue;
        uint32_t tag = op(BIU_TAG, ISC, line + l * 16, 0, LW);
        if ((tag & 0x1f) != (0x10u | (l & 0xf))) {
            if (s_res.ntag < MAXDIFF) {
                s_res.tagIdx[s_res.ntag] = l;
                s_res.tagVal[s_res.ntag] = tag;
            }
            s_res.ntag++;
        }
        for (unsigned w = 0; w < 4; w++) {
            uint32_t c = op(BIU_NODS, ISC, line + l * 16 + w * 4, 0, LW);
            if (c != codeSeed(i, l * 4 + w)) {
                if (s_res.ncode < MAXDIFF) {
                    s_res.codeIdx[s_res.ncode] = l * 4 + w;
                    s_res.codeVal[s_res.ncode] = c;
                }
                s_res.ncode++;
            }
        }
    }
    for (unsigned k = 0; k < 4; k++) vec[k] = saved[k];
    for (unsigned l = 0; l < 256; l++) op(BIU_TAG, ISC, line + l * 16, 0, SW);
    op(BIU_TAG, ISC, 0x80000080u, 0, SW);
}

#ifndef SKIP_ARMS
#define SKIP_ARMS
#endif
static const int s_skip[] = {-1, SKIP_ARMS};

static int skipped(unsigned i) {
    for (unsigned k = 0; k < sizeof(s_skip) / sizeof(s_skip[0]); k++) {
        if (s_skip[k] == (int)i) return 1;
    }
    return 0;
}

int main(void) {
    uint32_t line = (uint32_t)&s_page[0];
    void (*run)(unsigned, uint32_t) = (void (*)(unsigned, uint32_t))K1(runArm);
    uint32_t h = K1(bus_handler);
    s_stub[0] = 0x3c1a0000u | ((h + 0x8000u) >> 16); /* lui k0, %hi */
    s_stub[1] = 0x275a0000u | (h & 0xffffu);         /* addiu k0, k0, %lo */
    s_stub[2] = 0x03400008u;                         /* jr k0 */
    s_stub[3] = 0;

    for (uint32_t t = 0; t < T_RAM; t++) {
        addArm(BIU_DEFAULT, 0, LW, t);
        if (!s_targets[t].loadsOnly) addArm(BIU_DEFAULT, 0, SW, t);
    }
    static const uint32_t bius[] = {BIU_DEFAULT, BIU_TAG_DS, BIU_NODS, BIU_NOIS1};
    for (unsigned b = 0; b < 4; b++) {
        for (uint32_t t = 0; t < NTARGETS; t++) {
            for (uint32_t kind = SW; kind <= LB; kind++) {
                if (s_targets[t].loadsOnly && kind < LW) continue;
                addArm(bius[b], ISC, kind, t);
            }
        }
    }
    ramsyscall_printf("ISCBUS-START bcc=%08x line=%08x handler=%08x arms=%d\n", *(volatile uint32_t *)0xfffe0130, line,
                      h, s_narms);
    for (unsigned i = 0; i < s_narms; i++) {
        const struct Arm *a = &s_arms[i];
        if (skipped(i)) {
            ramsyscall_printf("SKIP %3d\n", i);
            continue;
        }
        ramsyscall_printf("RUN %3d biu=%08x isc=%d %s %s %08x\n", i, a->biu, a->sr ? 1 : 0, s_kind[a->kind],
                          s_targets[a->target].name, targetAddr(a->target, line));
        enterCriticalSection();
        run(i, line);
        leaveCriticalSection();
        const struct Result *r = &s_res;
        ramsyscall_printf("ARM %3d value=%08x v=%08x exc=%d cause=%08x epc=%08x badv=%08x code=%d", i, r->op.value,
                          r->op.v, r->op.count, r->op.cause, r->op.epc, r->op.badv, r->ncode);
        for (unsigned k = 0; k < r->ncode && k < MAXDIFF; k++)
            ramsyscall_printf(" w%03x=%08x", r->codeIdx[k], r->codeVal[k]);
        ramsyscall_printf(" tag=%d", r->ntag);
        for (unsigned k = 0; k < r->ntag && k < MAXDIFF; k++)
            ramsyscall_printf(" l%02x=%08x", r->tagIdx[k], r->tagVal[k]);
        ramsyscall_printf("\n");
    }
    ramsyscall_printf("ISCBUS-DONE\n");
    while (1) __asm__ __volatile__("");
}
