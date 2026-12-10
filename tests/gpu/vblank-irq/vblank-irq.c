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
 * The vblank IRQ (IRQ0) comes at the GP1(07h) Y2 line, and not at all when Y2
 * lies past the last line of the field. Measured on v0 and v2 GPUs: an NTSC
 * 480i field is 262 or 263 lines, and with Y2=108h (264), past the field, the
 * IRQ never arrives (SCPH-9002, v2plan ticket_10613d47; the beam never leaves
 * vblank either). Within the field the IRQ comes once a field, 262 or 263
 * hblanks apart. Y1=10h, Y2=100h is the default range.
 */

#include <stdint.h>

#include "common/hardware/counters.h"
#include "common/hardware/gpu.h"
#include "common/hardware/hwregs.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
#define NONE 0xffff
#define DISP_H 0x06c00200
#define MODE_I 0x08000024
#define DISP_V(y1, y2) (0x07000000 | (y1) | ((y2) << 10))

static int s_interruptsWereEnabled;
static uint16_t s_period[4];
static uint16_t s_pastField;

static void setup(uint32_t v) {
    GPU_STATUS = 0x00000000;
    GPU_STATUS = DISP_H;
    GPU_STATUS = v;
    GPU_STATUS = 0x05000000;
    GPU_STATUS = MODE_I;
    GPU_STATUS = 0x03000000;
}

// Waits up to `budget` hblanks for the vblank IRQ, clearing it first. Returns
// the hblanks it took, or NONE if none came within the budget.
static uint16_t waitIrq(uint16_t budget) {
    IREG = ~1u;
    uint16_t start = COUNTERS[1].value;
    while (!(IREG & 1)) {
        if ((uint16_t)(COUNTERS[1].value - start) > budget) return NONE;
    }
    IREG = ~1u;
    return COUNTERS[1].value - start;
}
)

CESTER_BEFORE_ALL(vblankIrq,
    s_interruptsWereEnabled = enterCriticalSection();
    IMASK = 0;
    COUNTERS[1].mode = 0x0100;

    // Y2=100h, within the field: the IRQ comes once a field. Sync on the first
    // one, then record four field lengths.
    setup(DISP_V(0x10, 0x100));
    waitIrq(1100);
    for (int f = 0; f < 4; f++) s_period[f] = waitIrq(1100);

    // Y2=108h, past a 262/263-line field: no IRQ for well over a field.
    setup(DISP_V(0x10, 0x108));
    waitIrq(1100);
    s_pastField = waitIrq(600);

    GPU_STATUS = 0x00000000;
    for (int f = 0; f < 4; f++) ramsyscall_printf("period %d: %d\n", f, s_period[f]);
    ramsyscall_printf("pastField: %d\n", s_pastField);
)

CESTER_AFTER_ALL(vblankIrq,
    GPU_STATUS = 0x00000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(vblankFiresWithinField, vblankIrq,
    for (int f = 0; f < 4; f++) {
        cester_assert_uint_ne(NONE, s_period[f]);
        cester_assert_int_eq(1, (s_period[f] == 262 || s_period[f] == 263));
    }
)

CESTER_TEST(noVblankPastField, vblankIrq,
    cester_assert_uint_eq(NONE, s_pastField);
)
