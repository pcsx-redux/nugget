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

// format on a slot with no card in it. The slot is slot 2, and never slot 1.
// format is called only when nothing in the slot answered 20 selects over some
// seconds and three sector reads, so a card or a PocketStation in the slot is
// left alone, and the case fails without calling format.

#include <stdint.h>

#include "tests/bios/memcard-files/card-util.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
    static uint8_t s_sector[128];

    // Three reads, all of which have to time out.
    static int slotIsEmpty(void) {
        int empty = 1;
        for (int i = 0; i < 3; i++) {
            int e = sectorRead(0x10, 0, s_sector);
            LOG("  raw read of slot 2: event %d, card status %02x\n", e, CU(cardStatus)(1));
            if (e != TIMEOUT) empty = 0;
        }
        return empty;
    }
)

// format returns 1 for success. Without a card it returns 1 too.
CESTER_TEST(format_without_a_card, ti,
    int kind = whatIsInSlot(1);
    LOG("FMT format without a card, slot 2 is %s\n", kind == SLOT_EMPTY ? "empty" : "NOT empty");
    CU(initCard)(0);
    CU(startCard)();
    CU(cardAuto)(0);
    openCardEvents();
    int ran = kind == SLOT_EMPTY && slotIsEmpty();
    int bad = -1;
    int opened = -1;
    int good = -1;
    int after = -1;
    if (ran) {
        LOG("  empty, calling format\n");
        bad = CU(format)("nodevice:");
        opened = syscall_open("bu10:X", 1);
        good = CU(format)("bu10:");
        LOG("  format(\"nodevice:\")=%d open(\"bu10:X\")=%d format(\"bu10:\")=%d\n", bad, opened, good);
        after = slotIsEmpty();
    } else {
        LOG("  REFUSED, something answered in slot 2\n");
    }
    closeCardEvents();
    CU(stopCard)();
    cester_assert_int_eq(1, ran);
    if (ran) {
        cester_assert_int_eq(0, bad);
        cester_assert_int_eq(-1, opened);
        cester_assert_int_eq(1, good);
        cester_assert_int_eq(1, after);
    }
)
