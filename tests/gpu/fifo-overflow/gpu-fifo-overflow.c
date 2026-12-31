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

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

/* What the GPU takes after more words were sent than its FIFO can hold.
 *
 * The FIFO is a ring of 16 words with a 5-bit count. Nothing stops a write to a
 * full ring: it replaces the oldest word, and the count goes on and wraps at 32.
 * The read position does not move. So with M words sent behind the command that
 * the GPU already holds, it takes M mod 32 words, from the slot of the first of
 * the M words on, and goes around the ring again for more than 16.
 *
 * Word i is a dot command and a position in one: 68h, i / 32 + 1 in blue and
 * i % 32 in red, which is also x = (i % 32) * 8, y = (i / 32 + 1) * 8. Each dot
 * that is drawn shows a pair of words taken one after the other.
 *
 * Commands like GP0(00h) and GP0(E3h) to GP0(E5h) take a slot like all others. But
 * once one is at the front, the GPU takes it at once, even while it draws.
 */

CESTER_BODY(
#define R32(a) (*(volatile uint32_t *)(a))
#define GP0 R32(0xbf801810)
#define GP1 R32(0xbf801814)
#define MADR R32(0xbf8010a0)
#define BCR R32(0xbf8010a4)
#define CHCR R32(0xbf8010a8)
#define DPCR R32(0xbf8010f0)
#define PHYS(p) ((uint32_t)(uintptr_t)(p) & 0xffffff)
#define WORDS 128
#define AREA_W 256
#define AREA_H 64
#define XY(x, y) (((uint32_t)(y) << 16) | (x))

    enum Blocker { TRIANGLE, LINE, POLYLINE, COPY, FILL, RECTANGLE, QUAD };
    enum First { DOTS, SETTING, RECT, TRI, QUADS, FLATLINE, SMALLFILL, SMALLCOPY };
    enum Way { LIST, LIST_LATER, CPU };

    static uint32_t s_blocker[16] __attribute__((aligned(16)));
    static uint32_t s_node[WORDS + 8] __attribute__((aligned(16)));
    static uint32_t s_next[8] __attribute__((aligned(16)));
    static uint16_t s_vram[AREA_W * AREA_H];
    static int s_timeouts;
    static int s_failed;
    static int s_runs;

    static uint32_t dot(int i) { return 0x68000000 | ((uint32_t)(i / 32 + 1) << 19) | ((uint32_t)(i % 32) << 3); }

    static int waitFor(uint32_t bits, int polls) {
        for (int i = 0; i < polls; i++) if ((GP1 & bits) == bits) return 1;
        return 0;
    }
    static void idle(void) { if (!waitFor(0x14000000, 2000000)) s_timeouts++; }
    static void pause(int n) { for (int i = 0; i < n; i++) (void)GP1; }

    static void setup(void) {
        CHCR = 0x401;
        GP1 = 0x00000000;
        GP1 = 0x03000001;
        GP1 = 0x04000001;
        GP0 = 0xe3000000;
        GP0 = 0xe4000000 | (511 << 10) | 1023;
        GP0 = 0xe5000000;
        GP0 = 0xe2000000;
        GP0 = 0xe6000000;
        GP0 = 0xe1000400;
        idle();
        GP0 = 0x02000000;
        GP0 = 0;
        GP0 = XY(1008, 256);
        idle();
    }

    // Something slow, away from the dots.
    static int makeBlocker(enum Blocker kind, uint32_t *w) {
        int n = 0;
        switch (kind) {
            case TRIANGLE:
                w[n++] = 0x20101010; w[n++] = XY(300, 100); w[n++] = XY(1000, 100); w[n++] = XY(300, 511);
                break;
            case LINE:
                w[n++] = 0x50101010; w[n++] = XY(300, 100); w[n++] = 0x00202020; w[n++] = XY(1000, 500);
                break;
            case POLYLINE:
                w[n++] = 0x48101010;
                for (int i = 0; i < 6; i++) w[n++] = XY(i & 1 ? 1000 : 300, 100 + i * 40);
                w[n++] = 0x55555555;
                break;
            case COPY:
                w[n++] = 0x80000000; w[n++] = XY(300, 100); w[n++] = XY(300, 300); w[n++] = XY(640, 180);
                break;
            case FILL:
                w[n++] = 0x02101010; w[n++] = XY(304, 100); w[n++] = XY(640, 400);
                break;
            case RECTANGLE:
                w[n++] = 0x60101010; w[n++] = XY(300, 100); w[n++] = XY(640, 400);
                break;
            case QUAD:
                w[n++] = 0x28101010; w[n++] = XY(300, 100); w[n++] = XY(1000, 100); w[n++] = XY(300, 511); w[n++] = XY(1000, 511);
                break;
        }
        return n;
    }

    // The positions are GP0(00h) if they are taken as commands.
    static int makeFirst(enum First first, uint32_t *w) {
        int n = 0;
        if (first == SETTING) w[n++] = 0xe2000000;
        if (first == RECT) { w[n++] = 0x60101010; w[n++] = XY(290, 40); w[n++] = XY(2, 2); }
        if (first == TRI) { w[n++] = 0x20101010; w[n++] = XY(280, 40); w[n++] = XY(284, 40); w[n++] = XY(280, 44); }
        if (first == QUADS) { w[n++] = 0x28101010; w[n++] = XY(280, 40); w[n++] = XY(284, 40); w[n++] = XY(280, 44); w[n++] = XY(284, 44); }
        if (first == FLATLINE) { w[n++] = 0x40101010; w[n++] = XY(280, 40); w[n++] = XY(290, 44); }
        if (first == SMALLFILL) { w[n++] = 0x02101010; w[n++] = XY(272, 40); w[n++] = XY(16, 2); }
        if (first == SMALLCOPY) { w[n++] = 0x80000000; w[n++] = XY(300, 101); w[n++] = XY(280, 40); w[n++] = XY(2, 2); }
        return n;
    }

    // If set, the words of the node behind the blocker, instead of first and dots.
    static const uint32_t *s_stream;

    // Sends the blocker, the first command and n dot words, then a node of next
    // dot words, and reads the dots back. Returns the number of words the CPU had
    // to add for the GPU to be idle.
    static int send(enum Blocker kind, enum First first, enum Way way, int n, int next) {
        setup();
        int nb = makeBlocker(kind, &s_blocker[1]);
        int total = makeFirst(first, &s_node[1]);
        for (int i = 0; i < n; i++) s_node[1 + total++] = s_stream ? s_stream[i] : dot(i);
        s_node[0] = ((uint32_t)total << 24) | (next ? PHYS(s_next) : 0xffffff);
        for (int i = 0; i < next; i++) s_next[1 + i] = dot(120 + i);
        s_next[0] = ((uint32_t)next << 24) | 0xffffff;
        s_blocker[0] = ((uint32_t)nb << 24) | PHYS(s_node);
        BCR = 0;
        if (way != LIST) {
            for (int i = 0; i < nb; i++) GP0 = s_blocker[1 + i];
            pause(kind == LINE ? 20 : 60);
        }
        if (way == CPU) {
            for (int i = 0; i < total; i++) GP0 = s_node[1 + i];
        } else {
            GP1 = 0x04000002;
            MADR = way == LIST ? PHYS(s_blocker) : PHYS(s_node);
            CHCR = 0x01000401;
            int i = 0;
            while (i < 200000 && (CHCR & 0x01000000)) i++;
            if (i == 200000) s_timeouts++;
        }
        waitFor(0x04000000, 60000);
        pause(500);
        CHCR = 0x401;
        GP1 = 0x04000001;
        // Positions in row 48, for a command that was cut off.
        int added = 0;
        while (!(GP1 & 0x04000000) && added < 6) {
            GP0 = XY(added * 8, 48);
            added++;
            pause(2000);
        }
        if (!(GP1 & 0x04000000)) GP1 = 0x01000000;
        idle();
        GP0 = 0xc0000000;
        GP0 = 0;
        GP0 = XY(AREA_W, AREA_H);
        if (!waitFor(0x08000000, 1000000)) s_timeouts++;
        for (int i = 0; i < AREA_W * AREA_H / 2; i++) {
            uint32_t v = GP0;
            s_vram[i * 2] = v;
            s_vram[i * 2 + 1] = v >> 16;
        }
        return added;
    }

    static int s_taken[64];

    // The dot words the GPU should take, in order. -1 for a word of the first
    // command. Returns their number, *added is what send() should return.
    static int expect(enum First first, int n, int next, int *added) {
        static const int lengths[] = {2, 1, 3, 4, 5, 3, 3, 4};
        int params = first == DOTS ? 0 : lengths[first];
        int total = params + n;
        int slots[16];
        for (int i = 0; i < total; i++) slots[i & 15] = i < params ? -1 : i - params;
        int len = lengths[first];
        int count;
        int taken = 0;
        int lost = 0;
        *added = 0;
        if (first == DOTS) { s_taken[taken++] = 0; s_taken[taken++] = 1; }
        if (first == TRI) {
            // Holds only the command word while it waits, and takes 3 more whatever the count.
            count = (total - 4) & 31;
        } else if (first == QUADS || first == SMALLCOPY) {
            // Hold only the command word too, but wait until the count is enough.
            count = (total - 1) & 31;
            if (count < len - 1) { *added = len - 1 - count; return 0; }
            count -= len - 1;
        } else {
            count = (total - len) & 31;
            // The last word of a dot, rectangle or fill is still counted. With 32 words
            // the count is 0, so the GPU waits, and takes the next word for that one.
            if (first != SETTING && first != FLATLINE && count == 31) { lost = 1; count = 0; }
        }
        for (int i = 0; i < count; i++) s_taken[taken++] = slots[(len + i) & 15];
        for (int i = lost; i < next; i++) s_taken[taken++] = 120 + i;
        *added = (lost && !next) || (taken & 1);
        return taken;
    }

    // The word that colored the dot at the position of word i, or -1.
    static int commandAt(int x, int y) {
        uint16_t v = s_vram[y * AREA_W + x];
        return v ? (((v >> 10) & 31) - 1) * 32 + (v & 31) : -1;
    }

    static void check(enum Blocker kind, enum First first, enum Way way, int n, int next) {
        int should;
        int taken = expect(first, n, next, &should);
        int added = send(kind, first, way, n, next);
        int wrong = added != should;
        int at = -1;
        int covered = 0;
        int polygon = (first == TRI && n > 13) || (first == QUADS && n > 12);
        for (int i = 0; i < WORDS; i++) {
            int want = -1;
            for (int j = 0; j + 1 < taken; j += 2) if (s_taken[j + 1] == i) want = s_taken[j];
            int got = commandAt((i % 32) * 8, (i / 32 + 1) * 8);
            // The small polygon in front can lose its own positions to the dots
            // and is then drawn among them, in color 2, 2, 2. That takes more than
            // 16 words behind its command word, and it covers a few dots at most.
            if (got == 34 && polygon && ++covered <= 4) continue;
            if (got != want) { if (at < 0) at = i; wrong++; }
        }
        // The cut off command is the last word taken.
        if (taken & 1) if (commandAt(0, 48) != s_taken[taken - 1]) wrong++;
        s_runs++;
        if (!wrong) return;
        s_failed++;
        ramsyscall_printf("blocker %d first %d way %d words %d next %d: %d wrong, at word %d, added %d for %d\n", kind, first, way, n, next, wrong, at, added, should);
    }

    // One dot, then k times op between more dots. The model is the ring with every
    // word counted. An op that comes out as a command does nothing.
    static void checkStream(uint32_t op, int before, int k, int after, enum Way way) {
        static uint32_t words[WORDS];
        static int16_t want[WORDS];
        int n = 0;
        int id = 0;
        for (int i = 0; i < before * 2; i++) words[n++] = dot(id++);
        for (int i = 0; i < k; i++) words[n++] = op;
        for (int i = 0; i < after * 2; i++) words[n++] = dot(id++);
        for (int i = 0; i < WORDS; i++) want[i] = -1;
        int should = 0;
        int left = -1;
        // Nothing but op in front: all of them are gone before the dots come.
        int start = before ? 0 : k;
        int count = (n - start - 2) & 31;
        int pending = -1;
        want[1] = 0;
        if (count == 31) { should = 1; count = 0; }
        for (int i = 0; i < count; i++) {
            int slot = (start + 2 + i) & 15;
            int at = -1;
            for (int j = start + 2; j < n; j++) if ((j & 15) == slot) at = j;
            int isOp = words[at] == op;
            int word = isOp ? -1 : ((words[at] >> 19) - 0xd01) * 32 + ((words[at] >> 3) & 31);
            if (pending >= 0) { if (!isOp) want[word] = pending; pending = -1; }
            else if (!isOp) pending = word;
        }
        if (pending >= 0) { should = 1; left = pending; }
        s_stream = words;
        int added = send(TRIANGLE, DOTS, way, n, 0);
        s_stream = 0;
        int wrong = added != should;
        for (int i = 0; i < WORDS; i++) if (commandAt((i % 32) * 8, (i / 32 + 1) * 8) != want[i]) wrong++;
        if (left >= 0) if (commandAt(0, 48) != left) wrong++;
        s_runs++;
        if (!wrong) return;
        s_failed++;
        ramsyscall_printf("op %08x, %d dots, %d times, %d dots, way %d: %d wrong, added %d for %d\n", op, before, k, after, way, wrong, added, should);
    }

    static uint32_t s_blocks[96] __attribute__((aligned(16)));

    // 48 dots in DMA blocks of size words. Returns how many are wrong.
    static int sendBlocks(int direction, int size) {
        setup();
        for (int i = 0; i < 96; i++) s_blocks[i] = dot(i);
        int nb = makeBlocker(TRIANGLE, s_blocker);
        for (int i = 0; i < nb; i++) GP0 = s_blocker[i];
        pause(60);
        GP1 = 0x04000000 | direction;
        MADR = PHYS(s_blocks);
        BCR = ((uint32_t)(96 / size) << 16) | size;
        CHCR = 0x01000201;
        int i = 0;
        while (i < 400000 && (CHCR & 0x01000000)) i++;
        if (i == 400000) s_timeouts++;
        waitFor(0x04000000, 60000);
        pause(500);
        CHCR = 0x401;
        GP1 = 0x01000000;
        GP1 = 0x04000001;
        idle();
        GP0 = 0xc0000000;
        GP0 = 0;
        GP0 = XY(AREA_W, AREA_H);
        if (!waitFor(0x08000000, 1000000)) s_timeouts++;
        for (i = 0; i < AREA_W * AREA_H / 2; i++) {
            uint32_t v = GP0;
            s_vram[i * 2] = v;
            s_vram[i * 2 + 1] = v >> 16;
        }
        int wrong = 0;
        for (i = 1; i < 96; i += 2) if (commandAt((i % 32) * 8, (i / 32 + 1) * 8) != i - 1) wrong++;
        return wrong;
    }

    static const uint8_t s_lengths[] = {12, 16, 17, 18, 19, 20, 25, 28, 30, 31, 32, 33, 34, 35, 36, 40, 48, 49, 50, 51, 64, 65, 66, 67, 97, 98, 106};
#define LENGTHS ((int)sizeof(s_lengths))

    static int s_interruptsWereEnabled;
    static uint32_t s_oldDPCR;
    static uint32_t s_oldIMASK;
)

CESTER_BEFORE_ALL(fifo_overflow,
    s_interruptsWereEnabled = enterCriticalSection();
    s_oldIMASK = R32(0xbf801074);
    s_oldDPCR = DPCR;
    R32(0xbf801074) = 0;
    DPCR = s_oldDPCR | 0x800;
)

CESTER_AFTER_ALL(fifo_overflow,
    GP1 = 0x00000000;
    DPCR = s_oldDPCR;
    R32(0xbf801070) = 0;
    R32(0xbf801074) = s_oldIMASK;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_BEFORE_EACH(fifo_overflow, testname, testindex,
    s_timeouts = 0;
    s_failed = 0;
    s_runs = 0;
)

// The control: up to 16 words behind the triangle arrive as sent.
CESTER_TEST(words_that_fit, fifo_overflow,
    for (int n = 2; n <= 16; n++) for (int way = LIST; way <= CPU; way++) check(TRIANGLE, DOTS, way, n, 0);
    cester_assert_int_eq(45, s_runs);
    cester_assert_int_eq(0, s_failed);
    cester_assert_int_eq(0, s_timeouts);
)

// The same for a list and for CPU writes.
CESTER_MAYBE_TEST(dots_behind_a_triangle, fifo_overflow,
    for (int way = LIST; way <= CPU; way++) for (int n = 17; n <= 106; n++) check(TRIANGLE, DOTS, way, n, 0);
    cester_assert_int_eq(270, s_runs);
    cester_assert_int_eq(0, s_failed);
    cester_assert_int_eq(0, s_timeouts);
)

CESTER_MAYBE_TEST(dots_behind_other_commands, fifo_overflow,
    for (int kind = LINE; kind <= QUAD; kind++) for (int i = 0; i < LENGTHS; i++) check(kind, DOTS, kind == QUAD ? LIST : LIST_LATER, s_lengths[i], 0);
    cester_assert_int_eq(6 * LENGTHS, s_runs);
    cester_assert_int_eq(0, s_failed);
    cester_assert_int_eq(0, s_timeouts);
)

CESTER_MAYBE_TEST(another_command_ahead_of_the_dots, fifo_overflow,
    for (int first = SETTING; first <= SMALLCOPY; first++) for (int i = 0; i < LENGTHS; i++) {
        // This one gives a copy of the wrong size.
        if (first == SMALLCOPY && s_lengths[i] == 31) continue;
        check(TRIANGLE, first, LIST, s_lengths[i], 0);
    }
    cester_assert_int_eq(7 * LENGTHS - 1, s_runs);
    cester_assert_int_eq(0, s_failed);
    cester_assert_int_eq(0, s_timeouts);
)

// The words of the next node go on where the count says.
CESTER_MAYBE_TEST(the_node_after_it, fifo_overflow,
    for (int next = 1; next <= 4; next++) for (int i = 0; i < LENGTHS; i++) check(TRIANGLE, DOTS, LIST, s_lengths[i], next);
    cester_assert_int_eq(4 * LENGTHS, s_runs);
    cester_assert_int_eq(0, s_failed);
    cester_assert_int_eq(0, s_timeouts);
)

// The commands that the GPU takes while it draws, and two that it doesn't.
CESTER_MAYBE_TEST(commands_between_the_dots, fifo_overflow,
    static const uint32_t ops[] = {0x00000000, 0x04000000, 0x05000000, 0x1e000000, 0xe0000000, 0xe3000000, 0xe4000000 | (511 << 10) | 1023, 0xe5000000, 0xe7000000, 0xef000000, 0xfa000000, 0xff000000, 0x01000000, 0xe6000000};
    static const uint8_t times[] = {0, 1, 2, 7, 13, 14, 15, 16, 18, 20};
#define OPS ((int)(sizeof(ops) / 4))
    for (int o = 0; o < OPS; o++) {
        for (int i = 0; i < 10; i++) checkStream(ops[o], 2, times[i], 7, LIST);
        checkStream(ops[o], 2, 14, 7, CPU);
        checkStream(ops[o], 9, 6, 1, LIST);
        checkStream(ops[o], 9, 14, 1, LIST);
    }
    cester_assert_int_eq(13 * OPS, s_runs);
    cester_assert_int_eq(0, s_failed);
    cester_assert_int_eq(0, s_timeouts);
)

// With nothing in front of them, any number is gone before the dots arrive.
CESTER_MAYBE_TEST(commands_right_behind_the_triangle, fifo_overflow,
    static const uint32_t ops[] = {0x00000000, 0x05000000, 0xe3000000, 0xe4000000 | (511 << 10) | 1023, 0xe5000000, 0xfa000000};
    for (int o = 0; o < 6; o++) for (int k = 1; k <= 41; k += 8) checkStream(ops[o], 0, k, 9, LIST);
    cester_assert_int_eq(36, s_runs);
    cester_assert_int_eq(0, s_failed);
    cester_assert_int_eq(0, s_timeouts);
)

// With GP1(04h)=1 the GPU asks for a block as long as less than 9 words are counted.
CESTER_MAYBE_TEST(blocks_of_each_size, fifo_overflow,
    static const uint8_t sizes[] = {1, 2, 3, 4, 6, 8, 12, 16};
    for (int i = 0; i < 8; i++) {
        // Blocks of 12 can get through in one piece, so give the large ones more tries.
        int full = 0;
        for (int j = 0; j < 20 && !full; j++) full = sendBlocks(1, sizes[i]);
        int empty = sendBlocks(2, sizes[i]);
        if ((full != 0) != (sizes[i] > 8) || empty) {
            s_failed++;
            ramsyscall_printf("blocks of %d: %d wrong with GP1(04h)=1, %d with 2\n", sizes[i], full, empty);
        }
    }
    cester_assert_int_eq(0, s_failed);
    cester_assert_int_eq(0, s_timeouts);
)
