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

/* SIO_CTRL bit 6 reset readback, both ports, graded against the silicon
   results in RESULTS.md.

   On a console, the output and the exit break go through SIO1. Its setup is
   saved and put back, and nothing is printed while it is changed. */

#include <stdint.h>

#include "common/syscalls/syscalls.h"

#define R16(a) (*(volatile uint16_t*)(a))
#define R32(a) (*(volatile uint32_t*)(a))

/* MODE, CTRL and BAUD as written before the reset */
#define SIO0_SETUP 0x003d, 0x1c01, 0x0088
#define SIO1_SETUP 0x007e, 0x0c27, 0x0012

struct Regs {
    uint32_t stat;
    uint16_t mode, ctrl, baud;
};

struct Result {
    struct Regs before, after, rewrite;
};

static struct Regs grab(uint32_t b) {
    struct Regs r;
    r.stat = R32(b + 4);
    r.mode = R16(b + 8);
    r.ctrl = R16(b + 10);
    r.baud = R16(b + 14);
    return r;
}

static void setup(uint32_t b, uint16_t mode, uint16_t ctrl, uint16_t baud) {
    R16(b + 8) = mode;
    R16(b + 14) = baud;
    R16(b + 10) = ctrl;
}

static struct Result measure(uint32_t b, uint16_t mode, uint16_t ctrl, uint16_t baud) {
    struct Result r;
    setup(b, mode, ctrl, baud);
    r.before = grab(b);
    R16(b + 10) = ctrl | 0x40;
    r.after = grab(b);
    R16(b + 10) = ctrl;
    r.rewrite = grab(b);
    return r;
}

static void show(const char* tag, const struct Regs* r) {
    ramsyscall_printf("%s stat=%03x mode=%04x ctrl=%04x baud=%04x\n", tag, r->stat & 0x7ff, r->mode, r->ctrl, r->baud);
}

static int report(int p, const struct Result* r, uint16_t mode, uint16_t ctrl, uint16_t baud) {
    ramsyscall_printf("SIORST port %d\n", p);
    show("SIORST before", &r->before);
    show("SIORST after ", &r->after);
    show("SIORST rewrite", &r->rewrite);
    /* The registers have to hold something for the reset to clear, and CTRL
       has to take writes again after it. */
    int ok = r->before.mode == mode && r->before.ctrl == ctrl && r->before.baud == baud;
    /* DSR/CTS (bits 7-8) are live inputs, left out of the check */
    ok = ok && (r->after.stat & 0x27f) == 0x005 && r->after.mode == 0 && r->after.ctrl == 0 && r->after.baud == 0;
    return ok && r->rewrite.mode == 0 && r->rewrite.ctrl == ctrl && r->rewrite.baud == 0;
}

int main(void) {
    uint32_t sr;
    __asm__ volatile("mfc0 %0, $12" : "=r"(sr));
    __asm__ volatile("mtc0 %0, $12" ::"r"(sr & ~1u));

    struct Result sio0 = measure(0xbf801040, SIO0_SETUP);
    R16(0xbf80104a) = 0x40;

    struct Regs saved = grab(0xbf801050);
    /* let the last character out: with the transmitter on, bit 2 is set when idle */
    if (saved.ctrl & 1) {
        for (int i = 0; i < 100000 && !(R32(0xbf801054) & 4); i++);
    }
    struct Result sio1 = measure(0xbf801050, SIO1_SETUP);
    R16(0xbf80105a) = 0x40;
    setup(0xbf801050, saved.mode, saved.ctrl, saved.baud);

    R32(0xbf801070) = ~((1u << 7) | (1u << 8));
    __asm__ volatile("mtc0 %0, $12" ::"r"(sr));

    int ok = report(0, &sio0, SIO0_SETUP);
    ok = report(1, &sio1, SIO1_SETUP) && ok;
    ramsyscall_printf(ok ? "SIORST-PASS\n" : "SIORST-FAIL\n");
    return ok ? 0 : 1;
}
