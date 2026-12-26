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

// clang-format off


// A sector that is due while the answer to a command is up waits until that
// answer is acknowledged, and then some more: the drive does not look for the
// acknowledge all the time. On a SCPH-7001 the sector comes 460us after the
// answer or later when the program acknowledges at once, and 383us after the
// acknowledge or later otherwise. Lagnacure Legend (Japan) writes its next
// command in that gap, and hangs when the sector comes before it.
CESTER_BODY(
struct AnswerGaps {
    int answers;
    int sectors;
    int close;
    int failed;
    uint32_t shortest;
};

static uint32_t gapUs(uint16_t from, uint16_t to) { return ((uint32_t)(uint16_t)(to - from) * 1000) / 4234; }
static void gapWait(uint32_t us) {
    uint16_t from = COUNTERS[2].value;
    while (gapUs(from, COUNTERS[2].value) < us);
}

// Polls for a cause without acknowledging it. Returns when it came.
static int gapPoll(uint16_t * at) {
    initializeTime();
    CDROM_REG0 = 1;
    do {
        uint8_t cause = CDROM_REG3_UC & 7;
        *at = COUNTERS[2].value;
        if (cause) return cause;
    } while (updateTime() < 2000000);
    return 0;
}
static void gapAck() {
    CDROM_REG0 = 1;
    CDROM_REG3_UC = 0x1f;
}

static struct AnswerGaps answerGaps(uint32_t hold) {
    struct AnswerGaps ret = {0, 0, 0, 1, 0xffffffff};
    static const uint8_t mode = 0x80;
    uint8_t response[16];
    if (!resetCDRom()) return ret;
    CDROM_REG0 = 0;
    CDROM_REG2 = mode;
    CDROM_REG1 = CDL_SETMODE;
    waitCDRomIRQ();
    ackCDRomCause();
    readResponse(response);
    if (!setLoc(0, 0x12, 0)) return ret;
    ret.failed = 0;
    COUNTERS[2].mode = 0x0200;
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_READN;
    // The Nop goes out 3 to 6.45ms after a sector, so that its answer often
    // comes just before the next sector is due, or just after it.
    for (int i = 0; i < 145; i++) {
        uint16_t sector;
        uint16_t answer;
        uint16_t acked;
        uint16_t next;
        int cause = gapPoll(&sector);
        gapAck();
        readResponse(response);
        if (!cause || (cause == 5)) {
            ret.failed = 1;
            break;
        }
        if (cause != 1) continue;
        gapWait(3000 + (i % 24) * 150);
        CDROM_REG0 = 0;
        CDROM_REG1 = CDL_NOP;
        cause = gapPoll(&answer);
        if (hold && (cause == 3)) gapWait(hold);
        gapAck();
        acked = COUNTERS[2].value;
        readResponse(response);
        if (cause == 1) {
            // The sector was faster. The answer comes next.
            cause = gapPoll(&next);
            gapAck();
            readResponse(response);
            if (cause == 3) continue;
        }
        if (cause != 3) {
            ret.failed = 1;
            break;
        }
        ret.answers++;
        cause = gapPoll(&next);
        gapAck();
        readResponse(response);
        if (cause != 1) break;
        ret.sectors++;
        uint32_t gap = gapUs(hold ? acked : answer, next);
        if (gap < ret.shortest) ret.shortest = gap;
        if (gap < 600) ret.close++;
    }
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_PAUSE;
    for (int i = 0; i < 4; i++) {
        waitCDRomIRQ();
        uint8_t cause = ackCDRomCause();
        readResponse(response);
        if (cause == 2) break;
    }
    return ret;
}
)

CESTER_TEST(sectorBehindAnAnswer, test_instances,
    struct AnswerGaps fast = answerGaps(0);
    struct AnswerGaps slow = answerGaps(1600);
    ramsyscall_printf("Sector behind an answer: at once %d of %d, %d close, shortest %dus; after 1.6ms %d of %d, %d close, shortest %dus\n", fast.sectors, fast.answers, fast.close, fast.shortest, slow.sectors, slow.answers, slow.close, slow.shortest);
    cester_assert_int_eq(0, fast.failed);
    cester_assert_int_eq(fast.answers, fast.sectors);
    cester_assert_int_gt(fast.sectors, 40);
    cester_assert_int_gt(fast.close, 0);
    cester_assert_uint_ge(fast.shortest, 440);
    cester_assert_int_eq(0, slow.failed);
    cester_assert_int_eq(slow.answers, slow.sectors);
    cester_assert_int_gt(slow.sectors, 40);
    cester_assert_int_gt(slow.close, 0);
    cester_assert_uint_ge(slow.shortest, 350);
)
