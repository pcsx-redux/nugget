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

#include "common/hardware/dma.h"
#include "common/syscalls/syscalls.h"
#include "tests/gpu/common/gpu-readback.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

/* What the GPU takes after more words were sent than its FIFO can hold.

/* Commands cut across the nodes of a list, behind a slow command.
 *
 * To the GPU a list is one stream of words. It doesn't know where a node ends, so
 * a header of a rectangle, a fill, a copy or a transfer may go on in the next node.
 * (Not one of a polygon or a line: the DMA request stays off in there.)
 *
 * The next node is fetched as soon as no word is left in the FIFO. While a slow
 * command is drawn, the GPU takes the start of the next one out of it: 1 word of
 * GP0(80h), GP0(A0h), GP0(C0h) and of a dot, 2 of any other rectangle and of a
 * fill. So a node of up to 16 words always has room.
 *
 * The rest of the command stays in the FIFO until it is executed. If it isn't there
 * because the count has wrapped to 0, the GPU waits for the word after it.
 */

CESTER_BODY(
#define MADR DMA_CTRL[DMA_GPU].MADR
#define BCR DMA_CTRL[DMA_GPU].BCR
#define CHCR DMA_CTRL[DMA_GPU].CHCR
#define PHYS(p) ((uint32_t)(uintptr_t)(p) & 0xffffff)
#define AREA_W 256
#define AREA_H 64
#define DOTS 20

    enum Slow { TRIANGLE, QUAD, POLYLINE, COPY, FILL, RECTANGLE, LINE, SLOWS };
    static const uint8_t s_slowWords[SLOWS] = {4, 5, 8, 4, 3, 3, 4};
    static const uint32_t s_slow[SLOWS][8] = {
        {0x20101010, 0x0064012c, 0x006403e8, 0x01ff012c},
        {0x28101010, 0x0064012c, 0x006403e8, 0x01ff012c, 0x01ff03e8},
        {0x48101010, 0x0064012c, 0x008c03e8, 0x00b4012c, 0x00dc03e8, 0x0104012c, 0x012c03e8, 0x55555555},
        {0x80000000, 0x0064012c, 0x012c012c, 0x00b40280},
        {0x02101010, 0x00640130, 0x01900280},
        {0x60101010, 0x0064012c, 0x01900280},
        {0x50101010, 0x0064012c, 0x00202020, 0x01f403e8},
    };

    // The commands that get cut, their length, and how many words the GPU holds.
    static const struct {
        uint32_t words[4];
        uint8_t length;
        uint8_t held;
        uint8_t data;
    } s_commands[] = {
        {{0xa0000000, 0x00280040, 0x000a0004}, 3, 1, 20},
        {{0xc0000000, 0x001401f4, 0x00020002}, 3, 1, 0},
        {{0x80000000, 0x001401f4, 0x00280040, 0x00080008}, 4, 1, 0},
        {{0x02808080, 0x00280040, 0x00080010}, 3, 2, 0},
        {{0x60808080, 0x00280040, 0x00070009}, 3, 2, 0},
        {{0x64808080, 0x00280040, 0x079e0000, 0x00070009}, 4, 2, 0},
        {{0x74808080, 0x00280040, 0x079e0000}, 3, 2, 0},
        {{0x68808080, 0x00280040}, 2, 1, 0},
    };
#define COMMANDS ((int)(sizeof(s_commands) / sizeof(s_commands[0])))

    static uint32_t s_stream[64];
    static int s_length;
    static uint32_t s_nodes[8][32] __attribute__((aligned(16)));
    static uint16_t s_expected[AREA_W * AREA_H];
    static uint16_t s_drawn[AREA_W * AREA_H];
    static uint16_t s_pattern[64];
    static uint32_t s_read[8];
    static uint32_t s_expectedRead[2];
    static int s_expectedReads;
    static int s_reads;
    static int s_failed;
    static int s_runs;
    static int s_nextAtOnce;

    static int s_interruptsWereEnabled;
    static uint32_t s_oldDPCR;
    static uint32_t s_oldIMASK;

    static void pause(int n) { for (int i = 0; i < n; i++) (void)GPU_STATUS; }
    static uint32_t dot(int i) { return 0x68000000 | ((uint32_t)(i / 32 + 1) << 19) | ((uint32_t)(i % 32) << 3); }

    static void setup(void) {
        CHCR = 0x401;
        gpuBasicSetup();
        gpuWaitIdle();
        for (int y = 0; y < 512; y += 256) {
            GPU_DATA = 0x02000000;
            GPU_DATA = gpuXY(0, y);
            GPU_DATA = gpuXY(1008, 256);
        }
        gpuUpload(500, 20, 8, 8, s_pattern, 0);
        // The CLUT of the sprites. Their texels are 0.
        gpuUpload(480, 30, 4, 1, 0, 0x7ab1);
        GPU_DATA = 0x01000000;
        gpuWaitIdle();
        s_reads = 0;
    }

    // The command, its data, then words that show as dots in which order they are taken.
    static void makeStream(int c) {
        s_length = 0;
        if (c >= 0) {
            for (int i = 0; i < s_commands[c].length; i++) s_stream[s_length++] = s_commands[c].words[i];
            for (int i = 0; i < s_commands[c].data; i++) s_stream[s_length++] = 0x40014000 + i * 0x20002;
        }
        for (int i = 0; i < DOTS; i++) s_stream[s_length++] = dot(i);
    }

    static void takeRead(void) { while ((GPU_STATUS & 0x08000000) && s_reads < 8) s_read[s_reads++] = GPU_DATA; }

    // Ends what the lost words left open, and reads the picture.
    static void finish(uint16_t *picture) {
        for (int i = 0; i < 60000 && (GPU_STATUS & 0x14000000) != 0x14000000; i++) takeRead();
        pause(300);
        takeRead();
        CHCR = 0x401;
        GPU_STATUS = 0x04000001;
        for (int i = 0; i < 40 && !(GPU_STATUS & 0x04000000); i++) {
            GPU_DATA = gpuXY(200 + i, 60);
            pause(300);
            takeRead();
        }
        if (!(GPU_STATUS & 0x04000000)) GPU_STATUS = 0x01000000;
        gpuWaitIdle();
        gpuRead(0, 0, AREA_W, AREA_H, picture);
    }

    // The same words one at a time, with the GPU idle.
    static void makeExpected(enum Slow slow) {
        setup();
        for (int i = 0; i < s_slowWords[slow]; i++) GPU_DATA = s_slow[slow][i];
        gpuWaitIdle();
        for (int i = 0; i < s_length; i++) {
            GPU_DATA = s_stream[i];
            pause(100);
            takeRead();
        }
        finish(s_expected);
        s_expectedReads = s_reads;
        for (int i = 0; i < 2; i++) s_expectedRead[i] = s_read[i];
    }

    static void addNode(int n, const uint32_t *words, int count, int last) {
        s_nodes[n][0] = ((uint32_t)count << 24) | (last ? 0xffffff : PHYS(s_nodes[n + 1]));
        for (int i = 0; i < count; i++) s_nodes[n][1 + i] = words[i];
    }

    // The slow command, cut words of the stream, in a node of their own or not, and
    // the rest in nodes of size words. Returns 1 if everything arrived.
    static int run(enum Slow slow, int cut, int size, int joined) {
        uint32_t first[24];
        int n = 0;
        int words = 0;
        setup();
        for (; words < s_slowWords[slow]; words++) first[words] = s_slow[slow][words];
        if (joined) for (int i = 0; i < cut; i++) first[words++] = s_stream[i];
        addNode(n++, first, words, 0);
        if (cut && !joined) addNode(n++, s_stream, cut, 0);
        int rest = n;
        for (int at = cut; at < s_length; at += size) {
            int left = s_length - at;
            addNode(n++, &s_stream[at], left < size ? left : size, left <= size);
        }
        GPU_STATUS = 0x04000002;
        BCR = 0;
        MADR = PHYS(s_nodes[0]);
        CHCR = 0x01000401;
        pause(300);
        // D2_MADR has the address of the node after the one that was sent.
        s_nextAtOnce = MADR != PHYS(s_nodes[rest]) && MADR != PHYS(s_nodes[rest - 1]);
        for (int i = 0; i < 200000 && (CHCR & 0x01000000); i++) takeRead();
        int hangs = (CHCR >> 24) & 1;
        finish(s_drawn);
        s_runs++;
        for (int i = 0; i < AREA_W * AREA_H; i++) if (s_drawn[i] != s_expected[i]) return 0;
        if (s_reads != s_expectedReads) return 0;
        for (int i = 0; i < s_reads && i < 2; i++) if (s_read[i] != s_expectedRead[i]) return 0;
        return !hangs;
    }

    // count words from the CPU behind the triangle, then one more if it isn't 0.
    // Returns the number of pixels that the command draws.
    static int cpuWords(int c, int count, uint32_t more, int *waits) {
        setup();
        for (int i = 0; i < 4; i++) GPU_DATA = s_slow[TRIANGLE][i];
        pause(100);
        for (int i = 0; i < count; i++) GPU_DATA = i < s_commands[c].length ? s_commands[c].words[i] : 0;
        for (int i = 0; i < 60000 && !(GPU_STATUS & 0x04000000); i++);
        pause(500);
        *waits = !(GPU_STATUS & 0x04000000);
        if (more) {
            GPU_DATA = more;
            pause(500);
        }
        GPU_STATUS = 0x01000000;
        gpuWaitIdle();
        gpuRead(0, 0, AREA_W, AREA_H, s_drawn);
        int pixels = 0;
        for (int i = 0; i < AREA_W * AREA_H; i++) pixels += s_drawn[i] != 0;
        s_runs++;
        return pixels;
    }

    static void fail(const char *what, int a, int b, int c, int d) {
        s_failed++;
        ramsyscall_printf("%s: %d %d %d %d\n", what, a, b, c, d);
    }
)

CESTER_BEFORE_ALL(split_commands,
    s_interruptsWereEnabled = enterCriticalSection();
    s_oldIMASK = IMASK;
    s_oldDPCR = DPCR;
    IMASK = 0;
    DPCR = s_oldDPCR | 0x800;
    for (int i = 0; i < 64; i++) s_pattern[i] = 0x2101 + i * 3;
)

CESTER_AFTER_ALL(split_commands,
    GPU_STATUS = 0x00000000;
    DPCR = s_oldDPCR;
    IREG = 0;
    IMASK = s_oldIMASK;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_BEFORE_EACH(split_commands, testname, testindex,
    g_gpuTimeouts = 0;
    s_failed = 0;
    s_runs = 0;
)

// The picture of the test is not empty, and the two read words are the ones in VRAM.
CESTER_TEST(the_words_do_something, split_commands,
    static const uint8_t pixels[] = {40, 0, 64, 128, 63, 63, 64, 1};
    for (int c = 0; c < COMMANDS; c++) {
        makeStream(c);
        makeExpected(TRIANGLE);
        int n = 0;
        for (int i = 0; i < AREA_W * AREA_H; i++) n += s_expected[i] != 0;
        cester_assert_int_eq(pixels[c] + DOTS / 2, n);
        cester_assert_int_eq(c == 1 ? 2 : 0, s_reads);
        if (c == 1) cester_assert_uint_eq(s_pattern[0] | ((uint32_t)s_pattern[1] << 16), s_read[0]);
        if (c == 1) cester_assert_uint_eq(s_pattern[8] | ((uint32_t)s_pattern[9] << 16), s_read[1]);
    }
    cester_assert_uint_eq(0, g_gpuTimeouts);
)

// A header cut anywhere, in nodes of up to 16 words.
CESTER_TEST(headers_across_two_nodes, split_commands,
    for (int c = 0; c < COMMANDS; c++) {
        makeStream(c);
        makeExpected(TRIANGLE);
        for (int joined = 0; joined < 2; joined++) for (int cut = 1; cut < s_commands[c].length; cut++) for (int size = 13; size <= 16; size++) {
            if (!run(TRIANGLE, cut, size, joined)) fail("command, cut, size, joined", c, cut, size, joined);
        }
    }
    cester_assert_int_eq(2 * 4 * 17, s_runs);
    cester_assert_int_eq(0, s_failed);
    cester_assert_uint_eq(0, g_gpuTimeouts);
)

// The rest comes at once if the GPU has taken all words before the cut, and else
// after the triangle. With 17 words, one is then lost in the first case.
CESTER_MAYBE_TEST(when_the_rest_is_sent, split_commands,
    for (int c = 0; c < COMMANDS; c++) {
        makeStream(c);
        makeExpected(TRIANGLE);
        for (int cut = 1; cut < s_commands[c].length; cut++) {
            int good = run(TRIANGLE, cut, 17, 0);
            if (s_nextAtOnce != (cut <= s_commands[c].held)) fail("command, cut, at once", c, cut, s_nextAtOnce, 0);
            // With less than it can hold before the cut, the GPU takes the 17th one.
            if (good != (cut != s_commands[c].held || s_commands[c].length == 2)) {
                fail("command, cut, intact", c, cut, good, 0);
            }
        }
    }
    cester_assert_int_eq(17, s_runs);
    cester_assert_int_eq(0, s_failed);
    cester_assert_uint_eq(0, g_gpuTimeouts);
)

// Dots behind each kind of slow command, in the same node or in the next ones.
CESTER_TEST(nodes_of_16_words, split_commands,
    makeStream(-1);
    for (int slow = 0; slow < SLOWS; slow++) {
        makeExpected(slow);
        for (int first = 0; first <= 3; first++) if (!run(slow, first, 16, 0)) fail("slow, own node", slow, first, 0, 0);
        for (int first = 0; first <= 16 - s_slowWords[slow]; first++) if (!run(slow, first, 16, 1)) fail("slow, same node", slow, first, 0, 0);
    }
    cester_assert_int_eq(SLOWS * (4 + 17) - 31, s_runs);
    cester_assert_int_eq(0, s_failed);
    cester_assert_uint_eq(0, g_gpuTimeouts);
)

// 32 words after the held ones: the count is 0, and the last word of the command is
// the next one that is sent.
CESTER_MAYBE_TEST(last_word_of_a_command, split_commands,
    int waits;
    // Fill and rectangle: their size is the word 32 later, or the one sent then.
    for (int c = 3; c <= 4; c++) {
        cester_assert_int_eq(0, cpuWords(c, 34, 0, &waits));
        cester_assert_int_eq(1, waits);
        cester_assert_int_eq(c == 3 ? 160 : 115, cpuWords(c, 34, 0x00050017, &waits));
        cester_assert_int_eq(0, cpuWords(c, 35, 0, &waits));
        cester_assert_int_eq(0, waits);
        cester_assert_int_eq(c == 3 ? 128 : 63, cpuWords(c, 18, 0, &waits));
        cester_assert_int_eq(0, waits);
    }
    // A dot waits as well, but has its position already.
    cester_assert_int_eq(0, cpuWords(7, 33, 0, &waits));
    cester_assert_int_eq(1, waits);
    cester_assert_int_eq(1, cpuWords(7, 33, 0x00050017, &waits));
    cester_assert_int_eq(1, waits);
    cester_assert_int_eq(1, cpuWords(7, 34, 0, &waits));
    cester_assert_int_eq(0, waits);
    cester_assert_uint_eq(0, g_gpuTimeouts);
)
