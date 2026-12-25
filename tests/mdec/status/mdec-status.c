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

// MDEC status register, end of output, tables, commands and output formats.
// The assert macros evaluate their arguments more than once, so nothing that
// touches the MDEC goes inside one.
//
// Everything goes through the CPU ports except the arm that needs DMA1. The
// table helpers end with a reset, so that nothing an earlier case left in the
// MDEC reaches the next decode. It is a precaution: a decode right after an
// upload, without a reset, is checked in reset_keeps_tables.

#include <stdint.h>

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#include "common/hardware/dma.h"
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

// In asm.s.
typedef void (*MdecCode)(uint32_t base, uint32_t value, uint32_t *out, uint32_t value2);
void mdec_run_cached(MdecCode code, uint32_t value, uint32_t *out, uint32_t value2);
void mdec_reset_read_0(uint32_t base, uint32_t value, uint32_t *out, uint32_t value2);
void mdec_reset_read_3(uint32_t base, uint32_t value, uint32_t *out, uint32_t value2);
void mdec_reset_read_5(uint32_t base, uint32_t value, uint32_t *out, uint32_t value2);
void mdec_reset_read_6(uint32_t base, uint32_t value, uint32_t *out, uint32_t value2);
void mdec_reset_read_16(uint32_t base, uint32_t value, uint32_t *out, uint32_t value2);
void mdec_reset_command_0(uint32_t base, uint32_t value, uint32_t *out, uint32_t value2);
void mdec_reset_command_1(uint32_t base, uint32_t value, uint32_t *out, uint32_t value2);
void mdec_reset_command_2(uint32_t base, uint32_t value, uint32_t *out, uint32_t value2);
void mdec_reset_command_3(uint32_t base, uint32_t value, uint32_t *out, uint32_t value2);
void mdec_reset_command_6(uint32_t base, uint32_t value, uint32_t *out, uint32_t value2);
void mdec_reset_command_16(uint32_t base, uint32_t value, uint32_t *out, uint32_t value2);
void mdec_reset_command_reads(uint32_t base, uint32_t value, uint32_t *out, uint32_t value2);
void mdec_load_read(uint32_t base, uint32_t value, uint32_t *out, uint32_t value2);
void mdec_sw0(uint32_t base, uint32_t value, uint32_t *out, uint32_t value2);
void mdec_sh0(uint32_t base, uint32_t value, uint32_t *out, uint32_t value2);
void mdec_sh2(uint32_t base, uint32_t value, uint32_t *out, uint32_t value2);
void mdec_sb0(uint32_t base, uint32_t value, uint32_t *out, uint32_t value2);
void mdec_sb1(uint32_t base, uint32_t value, uint32_t *out, uint32_t value2);
void mdec_sb2(uint32_t base, uint32_t value, uint32_t *out, uint32_t value2);
void mdec_sb3(uint32_t base, uint32_t value, uint32_t *out, uint32_t value2);

#define MDEC0 HW_U32(0x1f801820)
#define MDEC1 HW_U32(0x1f801824)
#define ST_EMPTY 0x80000000u
#define ST_FULL 0x40000000u
#define ST_BUSY 0x20000000u
#define ST_DREQ1 0x08000000u
#define ST_BLOCK(s) (((s) >> 16) & 7)
#define CMD_4BPP 0x20000000u
#define CMD_8BPP 0x28000000u
#define CMD_24BPP 0x30000000u
#define CMD_15BPP 0x38000000u
#define ENABLE 0x60000000u
#define EOB 0xfe00
// Quantizer scale 8 makes a coefficient worth its value times the quant entry.
#define COEF(q, v) ((uint16_t)(((q) << 10) | ((v) & 0x3ff)))

static const uint16_t s_standardScale[64] __attribute__((aligned(4))) = {
    0x5a82, 0x5a82, 0x5a82, 0x5a82, 0x5a82, 0x5a82, 0x5a82, 0x5a82,
    0x7d8a, 0x6a6d, 0x471c, 0x18f8, 0xe707, 0xb8e3, 0x9592, 0x8275,
    0x7641, 0x30fb, 0xcf04, 0x89be, 0x89be, 0xcf04, 0x30fb, 0x7641,
    0x6a6d, 0xe707, 0x8275, 0xb8e3, 0x471c, 0x7d8a, 0x18f8, 0x9592,
    0x5a82, 0xa57d, 0xa57d, 0x5a82, 0x5a82, 0xa57d, 0xa57d, 0x5a82,
    0x471c, 0x8275, 0x18f8, 0x6a6d, 0x9592, 0xe707, 0x7d8a, 0xb8e3,
    0x30fb, 0x89be, 0x7641, 0xcf04, 0xcf04, 0x7641, 0x89be, 0x30fb,
    0x18f8, 0xb8e3, 0x6a6d, 0x8275, 0x7d8a, 0x9592, 0x471c, 0xe707};
static const uint8_t s_zigzag[64] = {
    0,  1,  5,  6,  14, 15, 27, 28, 2,  4,  7,  13, 16, 26, 29, 42,
    3,  8,  12, 17, 25, 30, 41, 43, 9,  11, 18, 24, 31, 40, 44, 53,
    10, 19, 23, 32, 39, 45, 52, 54, 20, 22, 33, 38, 46, 51, 55, 60,
    21, 34, 37, 47, 50, 56, 59, 61, 35, 36, 48, 49, 57, 58, 62, 63};

// Halfwords and words alias here; the tests build with -fno-strict-aliasing.
static uint16_t s_in[4096] __attribute__((aligned(4)));
static uint8_t s_quant[128] __attribute__((aligned(4)));
static uint16_t s_scale[64] __attribute__((aligned(4)));
static uint32_t s_a[17000];
static uint32_t s_b[17000];
static uint8_t s_level[1024];
static uint32_t s_end;
static int s_words;
static uint32_t s_status;
static uint32_t s_random;
static uint32_t s_dpcr;
static int s_interruptsWereEnabled;

static void delay(int n) {
    while (n-- > 0) __asm__ volatile("nop");
}

// A write that follows the reset too soon is lost: see reset_takes_time.
static void reset(uint32_t enable) {
    MDEC1 = 0x80000000;
    delay(100);
    MDEC1 = enable;
    (void)MDEC1;
}

static void feed(const void *data, int words) {
    const uint32_t *in = (const uint32_t *)data;
    int timeout = 200000;
    while (words && timeout--) {
        if (MDEC1 & ST_FULL) continue;
        MDEC0 = *in++;
        words--;
    }
}

static uint32_t waitIdle(void) {
    uint32_t s = MDEC1;
    for (int i = 0; i < 200000 && (s & ST_BUSY); i++) s = MDEC1;
    return s;
}

static uint32_t sendQuant(uint32_t cmd) {
    MDEC0 = cmd;
    feed(s_quant, (cmd & 1) ? 32 : 16);
    return waitIdle();
}

static uint32_t sendScale(uint32_t cmd, const uint16_t *table, uint16_t flip) {
    for (int i = 0; i < 64; i++) s_scale[i] = table[i] ^ flip;
    MDEC0 = cmd;
    feed(s_scale, 32);
    return waitIdle();
}

static void uploadQuant(uint32_t cmd) {
    sendQuant(cmd);
    reset(ENABLE);
}

static void uploadScale(uint32_t cmd, const uint16_t *table) {
    sendScale(cmd, table, 0);
    reset(ENABLE);
}

static void flatQuant(int luma, int chroma) {
    for (int i = 0; i < 64; i++) {
        s_quant[i] = luma;
        s_quant[i + 64] = chroma;
    }
    uploadQuant(0x40000001);
}

static void tables(int luma, int chroma) {
    reset(ENABLE);
    flatQuant(luma, chroma);
    uploadScale(0x60000000, s_standardScale);
}

// Feeds and drains together. Ends when the MDEC is idle and empty, or makes no
// progress; s_end tells the two apart.
static int decode(uint32_t cmd, int words, uint32_t *out, int max) {
    const uint32_t *in = (const uint32_t *)s_in;
    int got = 0;
    int idle = 0;
    MDEC0 = cmd | words;
    while (idle < 20000) {
        uint32_t s = MDEC1;
        if (!(s & ST_EMPTY)) {
            if (got == max) break;
            out[got++] = MDEC0;
            idle = 0;
        } else if (words && !(s & ST_FULL)) {
            MDEC0 = *in++;
            words--;
            idle = 0;
        } else {
            if (!words && !(s & ST_BUSY)) break;
            idle++;
        }
    }
    s_end = MDEC1;
    return got;
}

static int pad(int halfwords) {
    while (halfwords & 63) s_in[halfwords++] = EOB;
    return halfwords / 2;
}

// Nothing the MDEC sends in these cases looks like this, so a word that was not
// written shows.
static void fillPattern(uint32_t *out, int words) {
    for (int i = 0; i < words; i++) out[i] = 0x5ac30000 + i;
}

static int differences(int words) {
    int d = 0;
    for (int i = 0; i < words; i++) d += s_a[i] != s_b[i];
    return d;
}

// With a quant table of 2, block i of a mono decode is a flat field of level
// first + i.
static int flatBlocks(int first, int count) {
    int h = 0;
    for (int i = 0; i < count; i++) {
        s_in[h++] = COEF(8, (first + i - 128) * 4);
        s_in[h++] = EOB;
    }
    return h;
}

static int noise(int amplitude) {
    s_random = s_random * 1103515245 + 12345;
    return (int)((s_random >> 16) % (2 * amplitude + 1)) - amplitude;
}

// Mono blocks in which every pixel row is different.
static int rowBlocks(int seed, int count) {
    int h = 0;
    s_random = seed;
    for (int i = 0; i < count; i++) {
        s_in[h++] = COEF(8, noise(150));
        s_in[h++] = COEF(0, 60 + noise(40));
        s_in[h++] = COEF(0, 130 + noise(60));
        s_in[h++] = EOB;
    }
    return pad(h);
}

// Some one-word blocks, then a block that starts in the first 32 parameter
// words and ends in the next 32. With only the first 32 sent the decoder is
// left waiting inside block number `count`.
static int splitInput(int count) {
    int h = flatBlocks(0x40, count);
    s_in[h++] = COEF(8, 0);
    for (int i = 0; i < 63; i++) s_in[h++] = COEF(0, 1);
    while (h < 128) s_in[h++] = EOB;
    return h / 2;
}

// Colour macroblocks with all 64 coefficients of every block present.
static int fullBlocks(int seed, int macroblocks, int amplitude, int withEnd, int changed) {
    int h = 0;
    s_random = seed;
    for (int b = 0; b < macroblocks * 6; b++) {
        s_in[h++] = COEF(8, noise(200) + (b == changed ? 9 : 0));
        for (int k = 1; k < 64; k++) s_in[h++] = COEF(0, noise(amplitude));
        if (withEnd) s_in[h++] = EOB;
    }
    return pad(h);
}

// Sends 32 of the words, lets the decoder settle, and returns the status.
static uint32_t startAndSettle(uint32_t cmd, int words) {
    reset(ENABLE);
    MDEC0 = cmd | words;
    feed(s_in, 32);
    delay(40000);
    return MDEC1;
}

// Reads the output one word at a time with the decoder settled in between, and
// follows Status.bit27, including the read that finds the output empty.
static int s_requestFirst;  // Words read before it was first set, -1 for never.
static int s_requestSets;   // How often it went from clear to set,
static int s_requestFalls;  // and from set to clear.
static int s_requestLeft;   // Words left at the last fall, -1 for none.
static int drainSettled(void) {
    int n = 0;
    int fall = -1;
    uint32_t last = 0;
    s_requestFirst = -1;
    s_requestSets = 0;
    s_requestFalls = 0;
    while (n < 2000) {
        uint32_t s = MDEC1;
        uint32_t request = s & ST_DREQ1;
        if (request && !last) {
            if (s_requestFirst < 0) s_requestFirst = n;
            s_requestSets++;
        } else if (!request && last) {
            s_requestFalls++;
            fall = n;
        }
        last = request;
        if (s & ST_EMPTY) break;
        (void)MDEC0;
        n++;
        delay(1500);
    }
    s_requestLeft = fall < 0 ? -1 : n - fall;
    return n;
}

)

CESTER_BEFORE_ALL(mdec_status,
    s_interruptsWereEnabled = enterCriticalSection();
    s_dpcr = DPCR;
    DPCR = s_dpcr | 0x80;
    // Before any table is sent. The scale table may still be the one of an
    // earlier program, so this is printed only. Quantizer scale 0 leaves the
    // quant table out of it.
    uint32_t before = MDEC1;
    reset(ENABLE);
    int h = 0;
    for (int b = 0; b < 6; b++) {
        s_in[h++] = COEF(0, 60 * b - 150);
        s_in[h++] = COEF(0, 100);
        s_in[h++] = COEF(3, -80);
        s_in[h++] = EOB;
    }
    int n = decode(CMD_24BPP, pad(h), s_a, 192);
    int grey = 0;
    for (int i = 0; i < n; i++) grey += s_a[i] == 0x80808080;
    ramsyscall_printf("MDEC no tables sent: status %08x, %d words, %d mid-grey\n", before, n, grey);
)

CESTER_AFTER_ALL(mdec_status,
    reset(0);
    DPCR = s_dpcr;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

// With the output drained, bits 18-16 name the block being read from the
// input: 4=Cr, 5=Cb, 0..3=Y1..Y4, and always 4 in mono.
CESTER_TEST(current_block_input, mdec_status,
    static const uint8_t field[6] = {4, 5, 0, 1, 2, 3};
    tables(2, 2);
    for (int k = 1; k < 14; k++) {
        for (int mono = 0; mono < 2; mono++) {
            startAndSettle(mono ? CMD_8BPP : CMD_15BPP, splitInput(k));
            int n = drainSettled();
            uint32_t s = MDEC1;
            int lumas = k / 6 * 4 + (k % 6 > 2 ? k % 6 - 2 : 0);
            cester_assert_int_eq(mono ? k * 16 : lumas * 32, n);
            cester_assert_uint_eq(ST_EMPTY | ST_BUSY, s & (ST_EMPTY | ST_BUSY));
            cester_assert_uint_eq(0x1f, s & 0xffff);
            cester_assert_uint_eq(mono ? 4 : field[k % 6], ST_BLOCK(s));
        }
    }
)

// They keep naming the decoder's block while output waits, not the block being
// read: with one macroblock decoded and Y1 next to be read, they say Y2.
CESTER_TEST(current_block_with_output, mdec_status,
    tables(2, 2);
    int h = 0;
    for (int b = 0; b < 6; b++) {
        s_in[h++] = COEF(8, b < 2 ? 0 : 100 * b - 400);
        s_in[h++] = EOB;
    }
    startAndSettle(CMD_15BPP, pad(h));
    int moves[3] = {-1, -1, -1};
    uint32_t first = ST_BLOCK(MDEC1);
    uint32_t last = first;
    for (int i = 0; i < 128; i++) {
        uint32_t s = MDEC1;
        cester_assert_uint_eq(0, s & ST_EMPTY);
        if (ST_BLOCK(s) != last) {
            cester_assert_uint_eq(last + 1, ST_BLOCK(s));
            if (last >= 1 && last < 4) moves[last - 1] = i;
            last = ST_BLOCK(s);
        }
        s_a[i] = MDEC0;
        delay(1500);
    }
    ramsyscall_printf("MDEC block field: starts at %d, moves at words %d %d %d\n", first, moves[0], moves[1], moves[2]);
    cester_assert_uint_eq(1, first);
    cester_assert_int_eq(15, moves[0]);
    cester_assert_int_eq(47, moves[1]);
    cester_assert_int_eq(79, moves[2]);
    cester_assert_uint_eq(4, last);
    // The words read are Y1 to Y4 in this order, greys 10, 13, 16 and 19.
    for (int i = 0; i < 128; i++) cester_assert_uint_eq((10 + i / 32 * 3) * 0x04210421u, s_a[i]);
)

// While the decoder still waits for input, Status.bit27 is set as long as there
// are more than 25 words of output. The remaining words can still be read. It
// does not change more than once on the way down, however long the output is.
CESTER_TEST(output_request_level, mdec_status,
    static const uint32_t cmds[14] = {CMD_4BPP, CMD_4BPP, CMD_4BPP, CMD_4BPP, CMD_8BPP, CMD_8BPP, CMD_8BPP, CMD_8BPP,
        CMD_15BPP, CMD_15BPP, CMD_15BPP, CMD_24BPP, CMD_24BPP, CMD_24BPP};
    static const uint8_t blocks[14] = {3, 4, 7, 12, 1, 2, 3, 12, 3, 6, 30, 3, 6, 30};
    static const uint16_t words[14] = {24, 32, 56, 96, 16, 32, 48, 192, 32, 128, 640, 48, 192, 960};
    tables(2, 2);
    for (int i = 0; i < 14; i++) {
        startAndSettle(cmds[i], splitInput(blocks[i]));
        s_words = drainSettled();
        int request = words[i] > 25;
        cester_assert_int_eq(words[i], s_words);
        cester_assert_int_eq(request ? 0 : -1, s_requestFirst);
        cester_assert_int_eq(request, s_requestSets);
        cester_assert_int_eq(request, s_requestFalls);
        cester_assert_int_eq(request ? 25 : -1, s_requestLeft);
    }
)

// The same level on the way up: 24 words of output, some of them read, then the
// input for one more 4bpp block of 8 words. 25 words do not set it, 26 do.
CESTER_TEST(output_request_rise, mdec_status,
    tables(2, 2);
    for (int read = 0; read < 9; read++) {
        // Three short blocks, then two of 64 halfwords. The first 32 words end
        // inside block 4, the next 32 inside block 5.
        int h = flatBlocks(0x40, 3);
        for (int b = 0; b < 2; b++) {
            s_in[h++] = COEF(8, 0);
            for (int i = 0; i < 63; i++) s_in[h++] = COEF(0, 1);
        }
        startAndSettle(CMD_4BPP, pad(h));
        for (int i = 0; i < read; i++) (void)MDEC0;
        delay(1500);
        s_status = MDEC1;
        cester_assert_uint_eq(0x3004003f, s_status);
        feed(s_in + 64, 32);
        delay(40000);
        s_status = MDEC1;
        cester_assert_uint_eq(read < 7 ? 0x3804001f : 0x3004001f, s_status);
        s_words = drainSettled();
        cester_assert_int_eq(32 - read, s_words);
        cester_assert_int_eq(read < 7 ? 25 : -1, s_requestLeft);
    }
)

// Once all parameters are used, it is set for any amount of output, and clears
// for the last word only.
CESTER_TEST(output_request_at_the_end, mdec_status,
    static const uint32_t cmds[12] = {CMD_4BPP, CMD_4BPP, CMD_4BPP, CMD_4BPP, CMD_4BPP, CMD_8BPP, CMD_8BPP, CMD_8BPP,
        CMD_15BPP, CMD_15BPP, CMD_24BPP, CMD_24BPP};
    static const uint8_t blocks[12] = {1, 2, 3, 4, 12, 1, 3, 12, 6, 30, 6, 30};
    static const uint16_t words[12] = {8, 16, 24, 32, 96, 16, 48, 192, 128, 640, 192, 960};
    tables(2, 2);
    for (int i = 0; i < 12; i++) {
        startAndSettle(cmds[i], pad(flatBlocks(0x40, blocks[i])));
        s_words = drainSettled();
        s_status = MDEC1;
        cester_assert_int_eq(words[i], s_words);
        cester_assert_int_eq(0, s_requestFirst);
        cester_assert_int_eq(1, s_requestSets);
        cester_assert_int_eq(1, s_requestFalls);
        cester_assert_int_eq(1, s_requestLeft);
        cester_assert_uint_eq(0x8004ffff | (cmds[i] & 0x18000000) >> 2, s_status);
    }
)

// Input is taken 32 words at a time: 31 complete blocks do not start the
// decoder, the 32nd word does.
CESTER_TEST(input_in_32_words, mdec_status,
    tables(2, 2);
    flatBlocks(0x40, 64);
    reset(ENABLE);
    MDEC0 = CMD_8BPP | 64;
    feed(s_in, 31);
    delay(40000);
    uint32_t s = MDEC1;
    cester_assert_uint_eq(ST_EMPTY | ST_BUSY, s & (ST_EMPTY | ST_BUSY));
    cester_assert_uint_eq(32, s & 0xffff);
    MDEC0 = ((uint32_t *)s_in)[31];
    delay(40000);
    s_status = MDEC1 & ST_EMPTY;
    cester_assert_uint_eq(0, s_status);
)

// So a parameter count that is no multiple of 32 is decoded as if rounded up,
// with whatever the input FIFO held in those places before.
CESTER_TEST(output_past_the_end, mdec_status,
    static const uint8_t counts[] = {1, 2, 5, 16, 31, 32, 33, 48, 63, 64, 65, 96};
    tables(2, 2);
    for (unsigned c = 0; c < sizeof(counts); c++) {
        int count = counts[c];
        int full = (count + 31) & ~31;
        for (int bpp = 4; bpp <= 8; bpp += 4) {
            reset(ENABLE);
            flatBlocks(0xc0, 32);
            s_words = decode(CMD_8BPP, 32, s_b, 2000);
            cester_assert_int_eq(512, s_words);
            flatBlocks(0x10, count);
            int got = decode(bpp == 4 ? CMD_4BPP : CMD_8BPP, count, s_a, 2000);
            cester_assert_int_eq(full * bpp * 2, got);
            cester_assert_uint_eq(bpp == 4 ? 0x8004ffff : 0x8204ffff, s_end);
            int wrong = 0;
            int per = bpp * 2;
            for (int i = 0; i < full; i++) {
                int level = i < count ? 0x10 + i : count > 32 ? 0x10 + i - 32 : 0xc0 + i;
                uint32_t expected = bpp == 4 ? ((level + 8) >> 4) * 0x11111111u : level * 0x01010101u;
                for (int j = 0; j < per; j++) wrong += s_a[i * per + j] != expected;
            }
            cester_assert_int_eq(0, wrong);
        }
    }
)

// In colour the made-up blocks rarely end on a macroblock. The MDEC then stays
// busy with no output: 32 blocks are five macroblocks, and Cr and Cb of a sixth.
CESTER_TEST(output_past_the_end_colour, mdec_status,
    tables(2, 2);
    flatBlocks(0x40, 32);
    decode(CMD_8BPP, 32, s_b, 2000);
    s_words = decode(CMD_15BPP, 6, s_a, 2000);
    cester_assert_int_eq(640, s_words);
    cester_assert_uint_eq(0xa600ffff, s_end);
    // FE00h up to a multiple of 32 words ends it cleanly.
    reset(ENABLE);
    s_words = decode(CMD_15BPP, pad(flatBlocks(0x40, 6)), s_b, 2000);
    cester_assert_int_eq(128, s_words);
    cester_assert_uint_eq(0x8604ffff, s_end);
    cester_assert_int_eq(0, differences(128));
)

// The output goes through two block buffers in turn. After a mono decode with an
// odd number of blocks, the reading side is one buffer off. Read as fast as it
// comes, each block of the next commands then starts with the first pixel row of
// the block before, and goes on with rows 2 to 8 of the block after. The last one
// is the last block but one. A reset ends it. An even number does no harm.
CESTER_TEST(odd_mono_block_count, mdec_status,
    static const uint32_t cmds[2] = {CMD_4BPP, CMD_8BPP};
    uint32_t *old = s_b;
    uint32_t *first = s_b + 200;
    uint32_t *next = s_b + 400;
    tables(2, 2);
    for (int c = 0; c < 2; c++) {
        int per = c ? 16 : 8;
        int row = per / 8;
        for (int count = 1; count < 8; count++) {
            // What each command gives after a reset.
            reset(ENABLE);
            decode(cmds[c], rowBlocks(1, 4), old, 200);
            reset(ENABLE);
            decode(cmds[c], rowBlocks(2, count), first, 200);
            for (int j = 0; j < 2; j++) {
                reset(ENABLE);
                s_words = decode(cmds[c], rowBlocks(3 + j, 6), next + j * 200, 200);
                cester_assert_int_eq(6 * per, s_words);
            }
            for (int withReset = 0; withReset < 2; withReset++) {
                reset(ENABLE);
                decode(cmds[c], rowBlocks(1, 4), s_a, 200);
                reset(ENABLE);
                s_words = decode(cmds[c], rowBlocks(2, count), s_a, 200);
                cester_assert_int_eq(count * per, s_words);
                if (withReset) reset(ENABLE);
                int late = (count & 1) && !withReset;
                // In the other buffer: the last block but one, or for a single
                // block the last one from before the reset.
                const uint32_t *before = count > 1 ? first + (count - 2) * per : old + 3 * per;
                for (int j = 0; j < 2; j++) {
                    const uint32_t *ref = next + j * 200;
                    s_words = decode(cmds[c], rowBlocks(3 + j, 6), s_a, 200);
                    cester_assert_int_eq(6 * per, s_words);
                    int wrong = 0;
                    int moved = 0;
                    for (int i = 0; i < 6 * per; i++) {
                        uint32_t expected = ref[i];
                        if (late) {
                            if (i < row) {
                                expected = before[i];
                            } else if (i % per < row || i >= 5 * per) {
                                expected = ref[i - per];
                            } else {
                                expected = ref[i + per];
                            }
                        }
                        wrong += s_a[i] != expected;
                        moved += s_a[i] != ref[i];
                    }
                    cester_assert_int_eq(0, wrong);
                    cester_assert_int_eq(late, moved > 5 * per);
                    before = ref + 5 * per;
                }
            }
        }
    }
)

// The quant table is stored in the order of the coefficients in the stream.
CESTER_TEST(quant_table_order, mdec_status,
    for (int model = 0; model < 2; model++) {
        tables(1, 1);
        for (int i = 0; i < 64; i++) {
            s_quant[i] = i + 1;
            s_quant[i + 64] = 1;
        }
        uploadQuant(0x40000001);
        for (int arm = 0; arm < 2; arm++) {
            if (arm) flatQuant(1, 1);
            int h = 0;
            for (int k = 1; k < 64; k++) {
                int raster = 0;
                while (s_zigzag[raster] != k) raster++;
                s_in[h++] = COEF(8, 0);
                s_in[h++] = COEF(k - 1, !arm ? 7 : 7 * ((model ? raster : k) + 1));
                s_in[h++] = EOB;
            }
            s_words = decode(CMD_8BPP, pad(h), arm ? s_b : s_a, 2000);
            cester_assert_int_eq(63 * 16, s_words);
        }
        // Raster order has to fail for each coefficient whose place differs
        // between the two orders: all but the first and the last two.
        int blocks = 0;
        for (int b = 0; b < 63; b++) {
            int wrong = 0;
            for (int i = 0; i < 16; i++) wrong += s_a[b * 16 + i] != s_b[b * 16 + i];
            blocks += wrong != 0;
        }
        cester_assert_int_eq(model ? 60 : 0, blocks);
    }
)

// The first table is for Y1..Y4, the second for both Cr and Cb, and MDEC(2)
// with bit 0 clear leaves the second alone.
CESTER_TEST(quant_table_split, mdec_status,
    static const uint8_t luma[4] = {1, 1, 4, 2};
    static const uint8_t chroma[4] = {1, 4, 1, 1};
    tables(1, 1);
    for (int arm = 0; arm < 4; arm++) {
        if (arm < 3) {
            flatQuant(luma[arm], chroma[arm]);
        } else {
            for (int i = 0; i < 64; i++) s_quant[i] = 2;
            uploadQuant(0x40000000);
        }
        int h = 0;
        for (int b = 0; b < 18; b++) {
            s_in[h++] = COEF(8, b == 0 || b == 7 || b >= 14 ? 100 : 0);
            s_in[h++] = EOB;
        }
        s_words = decode(CMD_24BPP, pad(h), s_a, 2000);
        cester_assert_int_eq(576, s_words);
        // One macroblock each with only Cr, only Cb, and only Y1..Y4 set. Every
        // pixel of all four blocks has to have the colour.
        uint32_t colour[3];
        colour[0] = chroma[arm] == 1 ? 0x807791 : 0x805cc6;
        colour[1] = chroma[arm] == 1 ? 0x957c80 : 0xd96f80;
        colour[2] = luma[arm] == 1 ? 0x8c8c8c : luma[arm] == 2 ? 0x999999 : 0xb2b2b2;
        for (int b = 0; b < 12; b++) {
            const uint8_t *pixel = (const uint8_t *)(s_a + b * 48);
            int wrong = 0;
            for (int i = 0; i < 192; i++) wrong += pixel[i] != ((colour[b / 4] >> (i % 3 * 8)) & 0xff);
            cester_assert_int_eq(0, wrong);
        }
    }
)

// Commands 0 and 4 to 7 take no parameters. They copy bits 25-28 to status bits
// 23-26 and bits 0-15 unchanged to status bits 0-15. Bits 16-24 do nothing.
// MDEC(1) is the control: same echo, but busy and counting.
CESTER_TEST(commands_without_function, mdec_status,
    static const uint32_t bits[] = {0, 1 << 25, 1 << 26, 1 << 27, 1 << 28, 0x1e000000, 0x01ff0000, 0x1fff0000};
    for (uint32_t cmd = 0; cmd < 8; cmd++) {
        if (cmd == 2 || cmd == 3) continue;
        for (int b = 0; b < 8; b++) {
            uint32_t echo = (bits[b] & 0x1e000000) >> 2;
            reset(ENABLE);
            MDEC0 = (cmd << 29) | bits[b] | 0x1234;
            uint32_t s = MDEC1;
            delay(3000);
            cester_assert_uint_eq((cmd == 1 ? 0xb0041233 : 0x80041234) | echo, s);
            s_status = MDEC1;
            cester_assert_uint_eq(s, s_status);
            // The next word is a parameter for MDEC(1), a command for the rest.
            MDEC0 = 5;
            delay(3000);
            s_status = MDEC1;
            cester_assert_uint_eq(cmd == 1 ? 0xb0041232 | echo : 0x80040005, s_status);
        }
    }
)

// MDEC(2) and MDEC(3) echo bits 25-28 as well; only bit 0 of MDEC(2) counts.
CESTER_TEST(table_commands, mdec_status,
    static const uint32_t bits[] = {0, 1 << 25, 1 << 26, 1 << 27, 1 << 28, 0x1e000000, 0x01ff0000, 0x1fff0000};
    for (int i = 0; i < 128; i++) s_quant[i] = 1;
    for (int b = 0; b < 8; b++) {
        uint32_t echo = (bits[b] & 0x1e000000) >> 2;
        for (uint32_t low = 0; low < 0x10000; low += 0x5555) {
            reset(ENABLE);
            MDEC0 = 0x40000000 | bits[b] | low;
            s_status = MDEC1;
            cester_assert_uint_eq(((low & 1) ? 0xb004001f : 0xb004000f) | echo, s_status);
            feed(s_quant, (low & 1) ? 32 : 16);
            s_status = waitIdle();
            cester_assert_uint_eq(0x8004ffff | echo, s_status);
            reset(ENABLE);
            MDEC0 = 0x60000000 | bits[b] | low;
            s_status = MDEC1;
            cester_assert_uint_eq(0xb004001f | echo, s_status);
            feed(s_standardScale, 32);
            s_status = waitIdle();
            cester_assert_uint_eq(0x8004ffff | echo, s_status);
        }
    }
)

// The unused command bits change nothing in the picture either, and commands 0
// and 4 to 7 leave the tables alone.
CESTER_TEST(unused_bits_and_picture, mdec_status,
    static const uint8_t cmds[5] = {0, 4, 5, 6, 7};
    tables(1, 1);
    int n = fullBlocks(5, 1, 30, 1, -1);
    s_words = decode(CMD_24BPP, n, s_a, 2000);
    cester_assert_int_eq(192, s_words);
    s_words = decode(CMD_24BPP | 0x01ff0000, n, s_b, 2000);
    cester_assert_int_eq(192, s_words);
    cester_assert_int_eq(0, differences(192));
    for (int i = 0; i < 5; i++) {
        MDEC0 = ((uint32_t)cmds[i] << 29) | 0x1fff0040;
        s_status = MDEC1;
        cester_assert_uint_eq(0x87840040, s_status);
        s_words = decode(CMD_24BPP, n, s_b, 2000);
        cester_assert_int_eq(192, s_words);
        cester_assert_int_eq(0, differences(192));
    }
    tables(2, 2);
    s_words = decode(CMD_24BPP, n, s_b, 2000);
    cester_assert_int_eq(192, s_words);
    cester_assert_int_ne(0, differences(192));
    // MDEC(2), then MDEC(3), with all unused bits set. Each has to undo a table
    // that changes the picture.
    for (int i = 0; i < 128; i++) s_quant[i] = 1;
    uploadQuant(0x5fffffff);
    s_words = decode(CMD_24BPP, n, s_b, 2000);
    cester_assert_int_eq(192, s_words);
    cester_assert_int_eq(0, differences(192));
    sendScale(0x60000000, s_standardScale, 0x100);
    reset(ENABLE);
    s_words = decode(CMD_24BPP, n, s_b, 2000);
    cester_assert_int_eq(192, s_words);
    cester_assert_int_ne(0, differences(192));
    uploadScale(0x7fffffff, s_standardScale);
    s_words = decode(CMD_24BPP, n, s_b, 2000);
    cester_assert_int_eq(192, s_words);
    cester_assert_int_eq(0, differences(192));
)

// DC only, quant 2: the block level is v/4, ties rounded towards zero, plus 128.
// 4bpp and 15bpp round that 8bit level to nearest and stop at the maximum.
// Signed output is the unsigned one with the top bit of each value inverted.
CESTER_TEST(output_depth_rounding, mdec_status,
    static const uint32_t cmds[5] = {CMD_8BPP, CMD_8BPP | 0x04000000, CMD_4BPP, CMD_4BPP | 0x04000000, CMD_15BPP};
    int wrong[5] = {0, 0, 0, 0, 0};
    tables(2, 2);
    for (int c = 0; c < 4; c++) {
        int h = 0;
        for (int v = -512; v < 512; v++) {
            s_in[h++] = COEF(8, v);
            s_in[h++] = EOB;
        }
        int per = c < 2 ? 16 : 8;
        reset(ENABLE);
        s_words = decode(cmds[c], pad(h), s_a, 17000);
        cester_assert_int_eq(1024 * per, s_words);
        for (int i = 0; i < 1024; i++) {
            int v = i - 512;
            int level = v < 0 ? 128 - ((1 - v) >> 2) : 128 + ((v + 1) >> 2);
            if (level > 255) level = 255;
            int nibble = (level + 8) >> 4;
            if (nibble > 15) nibble = 15;
            uint32_t expected = c < 2 ? level * 0x01010101u : nibble * 0x11111111u;
            if (c & 1) expected ^= c < 2 ? 0x80808080 : 0x88888888;
            for (int j = 0; j < per; j++) wrong[c] += s_a[i * per + j] != expected;
            s_level[i] = level;
        }
    }
    for (int part = 0; part < 1024; part += 128) {
        int h = 0;
        for (int i = 0; i < 192; i++) {
            s_in[h++] = COEF(8, i % 6 < 2 ? 0 : part + i / 6 * 4 + i % 6 - 2 - 512);
            s_in[h++] = EOB;
        }
        reset(ENABLE);
        s_words = decode(cmds[4], pad(h), s_a, 17000);
        cester_assert_int_eq(128 * 32, s_words);
        for (int i = 0; i < 128; i++) {
            int grey = (s_level[part + i] + 4) >> 3;
            if (grey > 31) grey = 31;
            for (int j = 0; j < 32; j++) wrong[4] += s_a[i * 32 + j] != grey * 0x04210421u;
        }
    }
    for (int c = 0; c < 5; c++) cester_assert_int_eq(0, wrong[c]);
)

// An AC level times its table entry times q_scale is cut to quarters (towards
// minus infinity) and made odd: an even result other than 0 moves one step
// towards 0. Levels 4 to 11 at 1x1 all give half a unit, 12 to 19 one and a
// half. With q_scale 0 the level counts double and stays as it is. All 63 AC
// entries hold the same level and the scale table is flat, so half a unit
// moves the first pixel by about 8.
CESTER_TEST(ac_rounding, mdec_status,
    static const uint8_t arms[9][3] = {{1, 1, 60}, {1, 2, 30}, {1, 3, 20}, {3, 1, 20}, {1, 8, 7}, {8, 1, 7}, {5, 3, 4}, {1, 16, 3}, {0, 1, 4}};
    // First pixel, from 0, for half units 1, 3, 5... and for 2, 4, 6... of a
    // q_scale 0 level. The second row is for the negative ones.
    static const uint8_t odd[2][8] = {{7, 23, 39, 55, 70, 86, 102, 118}, {8, 24, 39, 55, 71, 87, 102, 118}};
    static const uint8_t direct[2][5] = {{0, 31, 62, 94, 125}, {0, 31, 63, 94, 126}};
    static uint16_t flat[64];
    int blocks = 0;
    int uneven = 0;
    for (int i = 0; i < 64; i++) flat[i] = 0x7fff;
    for (int a = 0; a < 9; a++) {
        int q = arms[a][0];
        int wrong = 0;
        reset(ENABLE);
        flatQuant(arms[a][1], arms[a][1]);
        uploadScale(0x60000000, flat);
        for (int n = -arms[a][2]; n <= arms[a][2]; n++) {
            int h = 0;
            s_in[h++] = COEF(q, 0);
            while (h < 64) s_in[h++] = COEF(0, n);
            reset(ENABLE);
            s_words = decode(CMD_8BPP, pad(h), s_a, 17000);
            blocks += s_words == 16;
            int got = (int)(s_a[0] & 0xff) - 128;
            int expected;
            if (q == 0) {
                expected = n < 0 ? -direct[1][-n] : direct[0][n];
            } else {
                int w = (n * q * arms[a][1]) >> 2;
                if (w && !(w & 1)) w += w < 0 ? 1 : -1;
                expected = w == 0 ? 0 : w < 0 ? -odd[1][-w >> 1] : odd[0][w >> 1];
            }
            if (got != expected) ramsyscall_printf("q %d qt %d level %d: %d, not %d\n", q, arms[a][1], n, got, expected);
            wrong += got != expected;
            for (int i = 1; i < 16; i++) uneven += s_a[i] != s_a[0];
        }
        cester_assert_int_eq(0, wrong);
    }
    ramsyscall_printf("ac_rounding: %d blocks, %d words unlike the first\n", blocks, uneven);
    cester_assert_int_eq(121 + 61 + 41 + 41 + 15 + 15 + 9 + 7 + 9, blocks);
)

// Command bit 25 sets bit 15 of every 15bpp pixel and does nothing at the other
// depths. Bit 26 inverts the top bit of each component.
CESTER_TEST(signed_and_bit15, mdec_status,
    static const uint32_t cmds[4] = {CMD_15BPP, CMD_24BPP, CMD_8BPP, CMD_4BPP};
    static const uint32_t set[4] = {0x80008000, 0, 0, 0};
    static const uint32_t invert[4] = {0x42104210, 0x80808080, 0x80808080, 0x88888888};
    static const uint8_t sizes[4] = {128, 192, 96, 48};
    static const int16_t dc[6] = {120, -90, -300, -50, 180, 400};
    tables(2, 2);
    int h = 0;
    for (int b = 0; b < 6; b++) {
        s_in[h++] = COEF(8, dc[b]);
        s_in[h++] = COEF(0, 60);
        s_in[h++] = EOB;
    }
    int n = pad(h);
    for (int c = 0; c < 4; c++) {
        reset(ENABLE);
        int words = decode(cmds[c], n, s_a, 2000);
        cester_assert_int_eq(sizes[c], words);
        for (int bits = 1; bits < 4; bits++) {
            uint32_t flip = ((bits & 1) ? set[c] : 0) ^ ((bits & 2) ? invert[c] : 0);
            s_words = decode(cmds[c] | (bits << 25), n, s_b, 2000);
            cester_assert_int_eq(words, s_words);
            int wrong = 0;
            for (int i = 0; i < words; i++) wrong += (s_a[i] ^ s_b[i]) != flip;
            cester_assert_int_eq(0, wrong);
        }
    }
)

// Mono output wraps at 9 bits before it saturates at 8, so the brightest pixels
// of an overdriven block come out black and the darkest white.
CESTER_TEST(mono_wrap, mdec_status,
    static const uint32_t expected[4][2] = {
        {0xffff0000, 0x4f6a9bdc}, {0x246596b1, 0xffff0000}, {0xdc9b6a4f, 0x0000ffff}, {0x0000ffff, 0xb1966524}};
    tables(2, 2);
    for (int i = 0; i < 4; i++) {
        s_in[0] = COEF(8, (i & 1) ? -511 : 511);
        s_in[1] = COEF(0, (i & 2) ? -511 : 511);
        s_in[2] = EOB;
        reset(ENABLE);
        s_words = decode(CMD_8BPP, pad(3), s_a, 2000);
        cester_assert_int_eq(16, s_words);
        for (int j = 0; j < 16; j++) cester_assert_uint_eq(expected[i][j & 1], s_a[j]);
    }
)

// A block with all 64 coefficients needs no FE00h after it.
CESTER_TEST(full_block_without_end, mdec_status,
    tables(1, 1);
    s_words = decode(CMD_24BPP, fullBlocks(77, 1, 30, 1, -1), s_a, 2000);
    cester_assert_int_eq(192, s_words);
    s_words = decode(CMD_24BPP, fullBlocks(77, 1, 30, 0, -1), s_b, 2000);
    cester_assert_int_eq(192, s_words);
    cester_assert_uint_eq(0x8404ffff, s_end);
    cester_assert_int_eq(0, differences(192));
    s_words = decode(CMD_24BPP, fullBlocks(77, 1, 30, 0, 3), s_b, 2000);
    cester_assert_int_eq(192, s_words);
    cester_assert_int_ne(0, differences(192));
)

// Bits 0-2 of the scale table entries are not used, bit 3 is.
CESTER_TEST(scale_table_low_bits, mdec_status,
    tables(1, 1);
    int n = fullBlocks(99, 8, 40, 1, -1);
    s_words = decode(CMD_24BPP, n, s_a, 2000);
    cester_assert_int_eq(1536, s_words);
    for (int arm = 0; arm < 6; arm++) {
        uint16_t table[64];
        for (int i = 0; i < 64; i++) {
            uint16_t v = s_standardScale[i];
            table[i] = arm < 4 ? v ^ (1 << arm) : arm == 4 ? v & ~7 : v | 7;
        }
        uploadScale(0x60000000, table);
        s_words = decode(CMD_24BPP, n, s_b, 2000);
        cester_assert_int_eq(1536, s_words);
        if (arm == 3) {
            cester_assert_int_ne(0, differences(1536));
        } else {
            cester_assert_int_eq(0, differences(1536));
        }
    }
)

// A reset takes a few cycles. Until it is done, the MDEC does not answer: a read
// of MDEC1 returns whatever was last on the bus (an opcode, another register),
// or a mix with the old status, and a write to MDEC0 is nearly always lost. With
// the code in the i-cache and the write buffer empty, 6 nops are enough and 5
// are not. After two reads of MDEC1 it is over.
// Not in the emulator, whose reset takes no time.
CESTER_MAYBE_TEST(reset_takes_time, mdec_status,
    static const MdecCode reads[5] = {mdec_reset_read_0, mdec_reset_read_3, mdec_reset_read_5, mdec_reset_read_6, mdec_reset_read_16};
    static const MdecCode commands[7] = {mdec_reset_command_0, mdec_reset_command_1, mdec_reset_command_2, mdec_reset_command_3, mdec_reset_command_6, mdec_reset_command_16, mdec_reset_command_reads};
    static const uint8_t gaps[5] = {0, 3, 5, 6, 16};
    static const char *const names[7] = {"0 nops", "1 nop", "2 nops", "3 nops", "6 nops", "16 nops", "2 reads"};
    for (int i = 0; i < 5; i++) {
        uint32_t out[3];
        uint32_t example = 0x80040000;
        int right[3] = {0, 0, 0};
        for (int n = 0; n < 64; n++) {
            reset(ENABLE);
            MDEC0 = 0x1e00ffff;
            delay(100 + n);
            mdec_run_cached(reads[i], 0x80000000, out, 0);
            for (int j = 0; j < 3; j++) right[j] += out[j] == 0x80040000;
            if (out[0] != 0x80040000) example = out[0];
        }
        ramsyscall_printf("MDEC status %d nops after a reset: right %d %d %d of 64, first read e.g. %08x\n", gaps[i], right[0], right[1], right[2], example);
        cester_assert_int_eq(i < 3 ? 0 : 64, right[0]);
        cester_assert_int_eq(i < 1 ? 0 : 64, right[1]);
        cester_assert_int_eq(64, right[2]);
    }
    for (int i = 0; i < 7; i++) {
        int taken = 0;
        int lost = 0;
        for (int n = 0; n < 64; n++) {
            // A lost command leaves the status of a reset, not this one.
            reset(ENABLE);
            MDEC0 = 0x1e00ffff;
            delay(100 + n);
            mdec_run_cached(commands[i], 0x80000000, 0, 0x1e001234);
            delay(100);
            uint32_t s = MDEC1;
            taken += s == 0x87841234;
            lost += s == 0x80040000;
        }
        ramsyscall_printf("MDEC0 written %s after a reset: %d taken, %d lost\n", names[i], taken, lost);
        cester_assert_int_eq(64, taken + lost);
        if (i < 4) cester_assert_int_ge(lost, 48);
        if (i >= 4) cester_assert_int_eq(64, taken);
    }
)

// MDEC0 ignores the access width. It takes the whole register, moved up by 8
// bits per byte of address offset, so a byte store can start a command.
CESTER_TEST(narrow_command_stores, mdec_status,
    static const MdecCode stores[7] = {mdec_sw0, mdec_sh0, mdec_sb0, mdec_sb1, mdec_sh2, mdec_sb2, mdec_sb3};
    static const uint8_t shifts[7] = {0, 0, 0, 8, 16, 16, 24};
    static const char *const names[7] = {"sw+0", "sh+0", "sb+0", "sb+1", "sh+2", "sb+2", "sb+3"};
    static const uint32_t values[5] = {0x40000000, 0x00004000, 0x00000040, 0x1e00abcd, 0x0000001e};
    for (int i = 0; i < 7; i++) {
        uint32_t seen[5];
        for (int v = 0; v < 5; v++) {
            // Not the status of any store below, so a lost one shows.
            reset(ENABLE);
            MDEC0 = 0x1e00ffff;
            delay(100);
            s_status = MDEC1;
            cester_assert_uint_eq(0x8784ffff, s_status);
            stores[i](0x1f800000, values[v], 0, 0);
            delay(100);
            seen[v] = MDEC1;
            uint32_t bus = values[v] << shifts[i];
            uint32_t expected = 0x80040000 | ((bus & 0x1e000000) >> 2) | (bus & 0xffff);
            if ((bus >> 29) == 2) expected = 0xb004000f;
            cester_assert_uint_eq(expected, seen[v]);
        }
        ramsyscall_printf("MDEC0 %s of 40000000 4000 40 1e00abcd 1e: %08x %08x %08x %08x %08x\n", names[i], seen[0], seen[1], seen[2], seen[3], seen[4]);
    }
    reset(ENABLE);
)

// A reset keeps the quant and scale tables, also in the middle of a decode. The
// first decode comes right after the uploads, without a reset.
CESTER_TEST(reset_keeps_tables, mdec_status,
    reset(ENABLE);
    for (int i = 0; i < 64; i++) {
        s_quant[i] = 1 + (i & 7);
        s_quant[i + 64] = 2 + (i & 3);
    }
    sendQuant(0x40000001);
    sendScale(0x60000000, s_standardScale, 0x100);
    int n = fullBlocks(31, 1, 10, 1, -1);
    cester_assert_int_eq(224, n);
    s_words = decode(CMD_24BPP, n, s_a, 2000);
    cester_assert_int_eq(192, s_words);
    MDEC1 = 0x80000000;
    delay(100);
    s_status = MDEC1;
    cester_assert_uint_eq(0x80040000, s_status);
    MDEC1 = ENABLE;
    s_words = decode(CMD_24BPP, n, s_b, 2000);
    cester_assert_int_eq(192, s_words);
    cester_assert_int_eq(0, differences(192));
    // Every block is 65 halfwords, so 64 words stop the decoder inside Cb, with
    // Cr done.
    MDEC0 = CMD_24BPP | n;
    feed(s_in, 64);
    delay(40000);
    s_status = MDEC1;
    cester_assert_uint_eq(0xb405009f, s_status);
    reset(ENABLE);
    s_status = MDEC1;
    cester_assert_uint_eq(0x80040000, s_status);
    s_words = decode(CMD_24BPP, n, s_b, 2000);
    cester_assert_int_eq(192, s_words);
    cester_assert_int_eq(0, differences(192));
    // Another scale table, then another quant table, does show.
    sendScale(0x60000000, s_standardScale, 0);
    reset(ENABLE);
    s_words = decode(CMD_24BPP, n, s_b, 2000);
    cester_assert_int_eq(192, s_words);
    cester_assert_int_ne(0, differences(192));
    sendScale(0x60000000, s_standardScale, 0x100);
    flatQuant(1, 1);
    s_words = decode(CMD_24BPP, n, s_b, 2000);
    cester_assert_int_eq(192, s_words);
    cester_assert_int_ne(0, differences(192));
)

// Reading the output port while it is empty does not wait and takes nothing: it
// returns what the CPU bus held last, here the word loaded just before. The
// output of the next decode is complete, also when the port is read while the
// decoder is at its first block.
// Not in the emulator, which returns the last output word again.
CESTER_MAYBE_TEST(empty_output_read, mdec_status,
    static uint32_t word;
    static const uint32_t values[3] = {0x13572468, 0xeca9db97, 0};
    volatile uint32_t *ram = (volatile uint32_t *)((uintptr_t)&word | 0xa0000000);
    tables(2, 2);
    int n = fullBlocks(7, 1, 10, 1, -1);
    s_words = decode(CMD_15BPP, n, s_a, 2000);
    cester_assert_int_eq(128, s_words);
    for (int i = 0; i < 6; i++) {
        uint32_t got[2] = {0, 0};
        if (i == 3) reset(ENABLE);
        *ram = values[i % 3];
        uint32_t before = MDEC1;
        mdec_run_cached(mdec_load_read, (uintptr_t)ram, got, 0);
        s_status = MDEC1;
        cester_assert_uint_eq(ST_EMPTY, s_status & ST_EMPTY);
        cester_assert_uint_eq(before, s_status);
        cester_assert_uint_eq(values[i % 3], got[0]);
        cester_assert_uint_eq(values[i % 3], got[1]);
    }
    MDEC0 = CMD_15BPP | n;
    feed(s_in, 32);
    int empty = 0;
    for (int i = 0; i < 20; i++) {
        if (MDEC1 & ST_EMPTY) empty++;
        (void)MDEC0;
    }
    cester_assert_int_eq(20, empty);
    // decode() sends a command first, so this one is drained by hand.
    const uint32_t *in = (const uint32_t *)s_in + 32;
    int left = n - 32;
    int got = 0;
    for (int idle = 0; idle < 20000; idle++) {
        uint32_t s = MDEC1;
        if (!(s & ST_EMPTY) && got < 2000) {
            s_b[got++] = MDEC0;
            idle = 0;
        } else if (left && !(s & ST_FULL)) {
            MDEC0 = *in++;
            left--;
        }
    }
    cester_assert_int_eq(128, got);
    cester_assert_int_eq(0, differences(128));
)

// Bits 0-28 of a write to MDEC1 do nothing, whether the MDEC is idle or in the
// middle of a decode.
CESTER_TEST(control_bits_without_function, mdec_status,
    tables(2, 2);
    int n = fullBlocks(7, 2, 10, 1, -1);
    s_words = decode(CMD_15BPP, n, s_a, 2000);
    cester_assert_int_eq(256, s_words);
    for (int bit = 0; bit < 30; bit++) {
        uint32_t value = bit == 29 ? 0x1fffffff : 1u << bit;
        reset(ENABLE);
        MDEC1 = value | ENABLE;
        delay(50);
        s_status = MDEC1;
        cester_assert_uint_eq(0x80040000, s_status);
        // Stopped in the second macroblock.
        MDEC0 = CMD_15BPP | n;
        const uint32_t *in = (const uint32_t *)s_in;
        int left = n;
        int got = 0;
        int written = 0;
        for (int idle = 0; idle < 20000; idle++) {
            uint32_t s = MDEC1;
            if (!(s & ST_EMPTY) && got < 2000) {
                s_b[got++] = MDEC0;
                idle = 0;
                if (got == 20 || got == 150) {
                    cester_assert_uint_eq(ST_BUSY, s & ST_BUSY);
                    MDEC1 = value | ENABLE;
                    written++;
                }
            } else if (left && !(s & ST_FULL)) {
                MDEC0 = *in++;
                left--;
            }
        }
        cester_assert_int_eq(2, written);
        cester_assert_int_eq(256, got);
        cester_assert_int_eq(0, differences(256));
    }
)

// A command written while the busy bit is still set is lost, also when all the
// parameters of the last command have been sent and all its output was read, and
// only padding is left to go through. Once the bit is clear, the same command
// works.
// Not in the emulator, where the busy bit does not stay set for that long.
CESTER_MAYBE_TEST(command_while_busy, mdec_status,
    tables(2, 2);
    int h = 0;
    for (int b = 0; b < 6; b++) {
        s_in[h++] = COEF(8, 40 * b - 100);
        s_in[h++] = COEF(0, 20 + b);
        s_in[h++] = EOB;
    }
    s_words = decode(CMD_15BPP, pad(h), s_a, 2000);
    cester_assert_int_eq(128, s_words);
    while (h < 320) s_in[h++] = EOB;
    for (int late = 0; late < 2; late++) {
        reset(ENABLE);
        MDEC0 = CMD_15BPP | 160;
        const uint32_t *in = (const uint32_t *)s_in;
        int left = 160;
        int got = 0;
        for (int t = 0; t < 200000 && (left || got < 128); t++) {
            uint32_t s = MDEC1;
            if (!(s & ST_EMPTY)) {
                (void)MDEC0;
                got++;
            } else if (left && !(s & ST_FULL)) {
                MDEC0 = *in++;
                left--;
            }
        }
        // The busy bit stays set for about 270 clks more, so nothing comes
        // between these reads and the write.
        uint32_t busy = MDEC1;
        uint32_t before = late ? waitIdle() : MDEC1;
        MDEC0 = CMD_15BPP | 32;
        delay(4000);
        s_status = MDEC1;
        cester_assert_int_eq(0, left);
        cester_assert_int_eq(128, got);
        cester_assert_uint_eq(0xe604ffff, busy);
        if (!late) {
            cester_assert_uint_eq(0xe604ffff, before);
            // Nothing is waiting for parameters.
            cester_assert_uint_eq(0x8604ffff, s_status);
            continue;
        }
        cester_assert_uint_eq(0x8604ffff, before);
        cester_assert_uint_eq(0xb604001f, s_status);
        feed(s_in, 32);
        for (got = 0; got < 128; got++) {
            for (int t = 0; t < 20000 && (MDEC1 & ST_EMPTY); t++);
            s_b[got] = MDEC0;
        }
        cester_assert_int_eq(0, differences(128));
    }
)

// Output taken slowly. DMA1 blocks of 32 words are right at every depth, and so
// are single CPU reads at 15bpp. Single CPU reads at the other depths, once the
// decoder has had to wait for room, can return wrong words; how many depends on
// the timing, so those are printed.
CESTER_TEST(slow_reads, mdec_status,
    static const uint32_t cmds[4] = {CMD_4BPP, CMD_8BPP, CMD_24BPP, CMD_15BPP};
    static const uint16_t sizes[4] = {128, 256, 384, 256};
    tables(2, 2);
    for (int c = 0; c < 4; c++) {
        int h = 0;
        int count = c < 2 ? 16 : 12;
        for (int i = 0; i < count; i++) {
            int isChroma = c >= 2 && i % 6 < 2;
            s_in[h++] = COEF(8, isChroma ? 0 : 20 * i - 180);
            if (!isChroma) {
                s_in[h++] = COEF(0, 40);
                s_in[h++] = COEF(0, 90);
            }
            s_in[h++] = EOB;
        }
        // Everything fits the 32 words that go in before the first read.
        int n = pad(h);
        cester_assert_int_eq(32, n);
        s_words = decode(cmds[c], n, s_a, 2000);
        cester_assert_int_eq(sizes[c], s_words);
        fillPattern(s_b, sizes[c]);
        startAndSettle(cmds[c], n);
        for (int i = 0; i < sizes[c]; i++) {
            for (int t = 0; t < 20000 && (MDEC1 & ST_EMPTY); t++);
            s_b[i] = MDEC0;
            delay(700);
        }
        int cpu = differences(sizes[c]);
        // Words per 8 pixel row. s_a stays the picture read by CPU without pauses.
        int w = cmds[c] == CMD_15BPP ? 4 : 6;
        int dma[2] = {0, 0};
        int moved = 0;
        for (int pause = 0; pause < 2; pause++) {
            fillPattern(s_b, sizes[c]);
            startAndSettle(cmds[c], n);
            // Set once: after 32 words of a colour macroblock it points inside
            // the macroblock, to where DMA1 goes on.
            DMA_CTRL[DMA_MDECOUT].MADR = (uintptr_t)s_b;
            for (int i = 0; i < sizes[c]; i += 32) {
                if (pause) delay(8000);
                DMA_CTRL[DMA_MDECOUT].BCR = 0x00010020;
                DMA_CTRL[DMA_MDECOUT].CHCR = 0x01000200;
                int t = 0;
                while ((DMA_CTRL[DMA_MDECOUT].CHCR & 0x01000000) && t < 40000) t++;
                if (t == 40000) DMA_CTRL[DMA_MDECOUT].CHCR &= ~0x01000000;
                cester_assert_int_ne(40000, t);
            }
            // Mono comes as it is. DMA1 puts the four blocks of a colour
            // macroblock in place, two rows of two.
            for (int i = 0; i < sizes[c]; i++) {
                int to = i;
                if (c >= 2) {
                    int b = i / (w * 8) & 3;
                    int row = i / w & 7;
                    to = i / (w * 32) * (w * 32) + (b >> 1) * 16 * w + row * 2 * w + (b & 1) * w + i % w;
                }
                dma[pause] += s_b[to] != s_a[i];
                moved += s_b[i] != s_a[i];
            }
        }
        ramsyscall_printf("MDEC slow reads, arm %d: %d of %d words wrong by CPU, %d and %d by DMA1, %d moved by it\n", c, cpu, sizes[c], dma[0], dma[1], moved);
        if (c == 3) cester_assert_int_eq(0, cpu);
        cester_assert_int_eq(0, dma[0]);
        cester_assert_int_eq(0, dma[1]);
        if (c < 2) {
            cester_assert_int_eq(0, moved);
        } else {
            cester_assert_int_ne(0, moved);
        }
    }
)
