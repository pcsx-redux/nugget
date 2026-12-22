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
// Everything goes through the CPU ports except the arm that needs DMA1. A
// decode that follows a table upload or a mono decode starts from a reset: see
// odd_mono_block_count for why.
//
// SCPH-1000, 1001, 5501, 7001 and 9002 all pass. PCSX-Redux fails every case.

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

static uint32_t uploadQuant(uint32_t cmd) {
    MDEC0 = cmd;
    feed(s_quant, (cmd & 1) ? 32 : 16);
    uint32_t s = waitIdle();
    reset(ENABLE);
    return s;
}

static uint32_t uploadScale(uint32_t cmd, const uint16_t *table) {
    for (int i = 0; i < 64; i++) s_scale[i] = table[i];
    MDEC0 = cmd;
    feed(s_scale, 32);
    uint32_t s = waitIdle();
    reset(ENABLE);
    return s;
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

static int noise(int amplitude) {
    s_random = s_random * 1103515245 + 12345;
    return (int)((s_random >> 16) % (2 * amplitude + 1)) - amplitude;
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

// Reads the output one word at a time with the decoder settled in between.
// Returns the number of words, and how many were left when Status.bit27 fell,
// or -1 if it was never set.
static int drainSettled(int *leftAtFall) {
    int n = 0;
    int fall = -1;
    int seen = 0;
    while (n < 1000) {
        uint32_t s = MDEC1;
        if (s & ST_EMPTY) break;
        if (s & ST_DREQ1) {
            seen = 1;
            fall = -1;
        } else if (seen && fall < 0) {
            fall = n;
        }
        (void)MDEC0;
        n++;
        delay(1500);
    }
    *leftAtFall = seen ? n - fall : -1;
    return n;
}

)

CESTER_BEFORE_ALL(mdec_status,
    s_interruptsWereEnabled = enterCriticalSection();
    s_dpcr = DPCR;
    DPCR = s_dpcr | 0x80;
    // Before any table is sent. The scale table is undefined at power-up, so
    // this is printed only; quantizer scale 0 leaves the quant table out of it.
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
CESTER_MAYBE_TEST(current_block_input, mdec_status,
    static const uint8_t field[6] = {4, 5, 0, 1, 2, 3};
    tables(2, 2);
    for (int k = 1; k < 14; k++) {
        for (int mono = 0; mono < 2; mono++) {
            int left;
            startAndSettle(mono ? CMD_8BPP : CMD_15BPP, splitInput(k));
            int n = drainSettled(&left);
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
CESTER_MAYBE_TEST(current_block_with_output, mdec_status,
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
    for (int i = 0; i < 128; i++) cester_assert_uint_eq(s_a[i & ~31], s_a[i]);
    for (int b = 1; b < 4; b++) cester_assert_uint_ne(s_a[b * 32 - 32], s_a[b * 32]);
)

// While the decoder still waits for input, Status.bit27 sets at 32 words of
// output and clears once 25 are left. The remaining words can still be read.
CESTER_MAYBE_TEST(output_request_level, mdec_status,
    int left;
    tables(2, 2);
    startAndSettle(CMD_4BPP, splitInput(3));
    s_words = drainSettled(&left);
    cester_assert_int_eq(24, s_words);
    cester_assert_int_eq(-1, left);
    startAndSettle(CMD_4BPP, splitInput(4));
    s_words = drainSettled(&left);
    cester_assert_int_eq(32, s_words);
    cester_assert_int_eq(25, left);
    startAndSettle(CMD_4BPP, splitInput(7));
    s_words = drainSettled(&left);
    cester_assert_int_eq(56, s_words);
    cester_assert_int_eq(25, left);
    startAndSettle(CMD_8BPP, splitInput(1));
    s_words = drainSettled(&left);
    cester_assert_int_eq(16, s_words);
    cester_assert_int_eq(-1, left);
    startAndSettle(CMD_8BPP, splitInput(3));
    s_words = drainSettled(&left);
    cester_assert_int_eq(48, s_words);
    cester_assert_int_eq(25, left);
    startAndSettle(CMD_15BPP, splitInput(6));
    s_words = drainSettled(&left);
    cester_assert_int_eq(128, s_words);
    cester_assert_int_eq(25, left);
    startAndSettle(CMD_24BPP, splitInput(6));
    s_words = drainSettled(&left);
    cester_assert_int_eq(192, s_words);
    cester_assert_int_eq(25, left);
)

// Once all parameters are used, it is set for any amount of output, and clears
// for the last word only.
CESTER_MAYBE_TEST(output_request_at_the_end, mdec_status,
    int left;
    tables(2, 2);
    for (int k = 1; k < 6; k++) {
        startAndSettle(CMD_4BPP, pad(flatBlocks(0x40, k)));
        s_words = drainSettled(&left);
        cester_assert_int_eq(k * 8, s_words);
        cester_assert_int_eq(1, left);
        s_status = MDEC1;
        cester_assert_uint_eq(0x8004ffff, s_status);
    }
)

// Input is taken 32 words at a time: 31 complete blocks do not start the
// decoder, the 32nd word does.
CESTER_MAYBE_TEST(input_in_32_words, mdec_status,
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
CESTER_MAYBE_TEST(output_past_the_end, mdec_status,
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
            if (bpp == 4) continue;
            int wrong = 0;
            for (int i = 0; i < full; i++) {
                int level = i < count ? 0x10 + i : count > 32 ? 0x10 + i - 32 : 0xc0 + i;
                for (int j = 0; j < 16; j++) wrong += s_a[i * 16 + j] != level * 0x01010101u;
            }
            cester_assert_int_eq(0, wrong);
        }
    }
)

// In colour the made-up blocks rarely end on a macroblock. The MDEC then stays
// busy with no output: 32 blocks are five macroblocks, and Cr and Cb of a sixth.
CESTER_MAYBE_TEST(output_past_the_end_colour, mdec_status,
    tables(2, 2);
    flatBlocks(0x40, 32);
    decode(CMD_8BPP, 32, s_b, 2000);
    s_words = decode(CMD_15BPP, 6, s_a, 2000);
    cester_assert_int_eq(640, s_words);
    cester_assert_uint_eq(0xa600ffff, s_end);
    // FE00h up to a multiple of 32 words ends it cleanly.
    reset(ENABLE);
    s_words = decode(CMD_15BPP, pad(flatBlocks(0x40, 6)), s_a, 2000);
    cester_assert_int_eq(128, s_words);
    cester_assert_uint_eq(0x8604ffff, s_end);
)

// After a mono decode with an odd number of blocks, the output of the next
// commands comes one block late, starting with an old block. A reset ends it.
CESTER_MAYBE_TEST(odd_mono_block_count, mdec_status,
    tables(2, 2);
    for (int count = 1; count < 8; count++) {
        for (int withReset = 0; withReset < 2; withReset++) {
            reset(ENABLE);
            decode(CMD_8BPP, pad(flatBlocks(0x40, count)), s_a, 2000);
            if (withReset) reset(ENABLE);
            s_words = decode(CMD_8BPP, pad(flatBlocks(0xa0, 6)), s_a, 2000);
            cester_assert_int_eq(96, s_words);
            int late = (count & 1) && !withReset;
            for (int i = late; i < 6; i++) cester_assert_uint_eq((0xa0 + i - late) * 0x01010101u, s_a[i * 16]);
            if (late) cester_assert_uint_ne(0xa0a0a0a0, s_a[0]);
        }
    }
)

// The quant table is stored in the order of the coefficients in the stream.
CESTER_MAYBE_TEST(quant_table_order, mdec_status,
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
        int wrong = differences(63 * 16);
        if (model) {
            cester_assert_int_ne(0, wrong);
        } else {
            cester_assert_int_eq(0, wrong);
        }
    }
)

// The first table is for Y1..Y4, the second for both Cr and Cb, and MDEC(2)
// with bit 0 clear leaves the second alone.
CESTER_MAYBE_TEST(quant_table_split, mdec_status,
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
        cester_assert_uint_eq(chroma[arm] == 1 ? 0x807791 : 0x805cc6, s_a[0] & 0xffffff);
        cester_assert_uint_eq(chroma[arm] == 1 ? 0x957c80 : 0xd96f80, s_a[192] & 0xffffff);
        cester_assert_uint_eq(luma[arm] == 1 ? 0x8c8c8c : luma[arm] == 2 ? 0x999999 : 0xb2b2b2, s_a[384] & 0xffffff);
    }
)

// Commands 0 and 4 to 7 take no parameters. They copy bits 25-28 to status bits
// 23-26 and bits 0-15 unchanged to status bits 0-15. Bits 16-24 do nothing.
// MDEC(1) is the control: same echo, but busy and counting.
CESTER_MAYBE_TEST(commands_without_function, mdec_status,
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
CESTER_MAYBE_TEST(table_commands, mdec_status,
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
CESTER_MAYBE_TEST(unused_bits_and_picture, mdec_status,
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
        s_words = decode(CMD_24BPP, n, s_b, 2000);
        cester_assert_int_eq(192, s_words);
        cester_assert_int_eq(0, differences(192));
    }
    tables(2, 2);
    s_words = decode(CMD_24BPP, n, s_b, 2000);
    cester_assert_int_eq(192, s_words);
    cester_assert_int_ne(0, differences(192));
    for (int i = 0; i < 128; i++) s_quant[i] = 1;
    uploadQuant(0x5fffffff);
    uploadScale(0x7fffffff, s_standardScale);
    s_words = decode(CMD_24BPP, n, s_b, 2000);
    cester_assert_int_eq(192, s_words);
    cester_assert_int_eq(0, differences(192));
)

// DC only, quant 2: the block level is v/4, ties rounded towards zero, plus 128.
// 4bpp and 15bpp round that 8bit level to nearest and stop at the maximum.
// Signed output is the unsigned one with the top bit of each value inverted.
CESTER_MAYBE_TEST(output_depth_rounding, mdec_status,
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

// Command bit 25 sets bit 15 of every 15bpp pixel and does nothing at the other
// depths. Bit 26 inverts the top bit of each component.
CESTER_MAYBE_TEST(signed_and_bit15, mdec_status,
    static const uint32_t cmds[4] = {CMD_15BPP, CMD_24BPP, CMD_8BPP, CMD_4BPP};
    static const uint32_t set[4] = {0x80008000, 0, 0, 0};
    static const uint32_t invert[4] = {0x42104210, 0x80808080, 0x80808080, 0x88888888};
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
        cester_assert_int_ne(0, words);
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
CESTER_MAYBE_TEST(mono_wrap, mdec_status,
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
CESTER_MAYBE_TEST(full_block_without_end, mdec_status,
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
CESTER_MAYBE_TEST(scale_table_low_bits, mdec_status,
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
// are not; stores still in the write buffer make it longer, so those two are
// only printed. After two reads of MDEC1 it is over.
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
        if (i < 2) cester_assert_int_eq(0, right[0]);
        if (i == 4) cester_assert_int_eq(64, right[0]);
        cester_assert_int_eq(64, right[2]);
    }
    for (int i = 0; i < 7; i++) {
        int taken = 0;
        int lost = 0;
        for (int n = 0; n < 64; n++) {
            reset(ENABLE);
            delay(100 + n);
            mdec_run_cached(commands[i], 0x80000000, 0, 0x1e001234);
            delay(100);
            uint32_t s = MDEC1;
            taken += s == 0x87841234;
            lost += s == 0x80040000;
        }
        ramsyscall_printf("MDEC0 written %s after a reset: %d taken, %d lost\n", names[i], taken, lost);
        cester_assert_int_eq(64, taken + lost);
        if (i == 0) cester_assert_int_ne(0, lost);
        if (i > 4) cester_assert_int_eq(64, taken);
    }
)

// MDEC0 ignores the access width. It takes the whole register, moved up by 8
// bits per byte of address offset, so a byte store can start a command.
CESTER_MAYBE_TEST(narrow_command_stores, mdec_status,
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

// A reset keeps the quant and scale tables, also in the middle of a decode.
CESTER_MAYBE_TEST(reset_keeps_tables, mdec_status,
    tables(1, 1);
    for (int i = 0; i < 64; i++) {
        s_quant[i] = 1 + (i & 7);
        s_quant[i + 64] = 2 + (i & 3);
    }
    uploadQuant(0x40000001);
    int n = fullBlocks(31, 1, 10, 1, -1);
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
    MDEC0 = CMD_24BPP | n;
    feed(s_in, 20);
    reset(ENABLE);
    s_words = decode(CMD_24BPP, n, s_b, 2000);
    cester_assert_int_eq(192, s_words);
    cester_assert_int_eq(0, differences(192));
    flatQuant(1, 1);
    s_words = decode(CMD_24BPP, n, s_b, 2000);
    cester_assert_int_eq(192, s_words);
    cester_assert_int_ne(0, differences(192));
)

// Output taken slowly. DMA1 blocks of 32 words are right at every depth, and so
// are single CPU reads at 15bpp. Single CPU reads at the other depths, once the
// decoder has had to wait for room, can return wrong words; how many depends
// on the timing, so those are printed.
CESTER_MAYBE_TEST(slow_reads, mdec_status,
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
        startAndSettle(cmds[c], n);
        for (int i = 0; i < sizes[c]; i++) {
            for (int t = 0; t < 20000 && (MDEC1 & ST_EMPTY); t++);
            s_b[i] = MDEC0;
            delay(700);
        }
        int cpu = differences(sizes[c]);
        int dma = 0;
        for (int pause = 0; pause < 2; pause++) {
            startAndSettle(cmds[c], n);
            for (int i = 0; i < sizes[c]; i += 32) {
                if (pause) delay(8000);
                DMA_CTRL[DMA_MDECOUT].MADR = (uintptr_t)(s_b + i);
                DMA_CTRL[DMA_MDECOUT].BCR = 0x00010020;
                DMA_CTRL[DMA_MDECOUT].CHCR = 0x01000200;
                int t = 0;
                while ((DMA_CTRL[DMA_MDECOUT].CHCR & 0x01000000) && t < 40000) t++;
                cester_assert_int_ne(40000, t);
            }
            // DMA1 puts the blocks of a colour macroblock in place, so there the
            // transfer without pauses is the reference.
            if (c < 2 || pause) dma += differences(sizes[c]);
            for (int i = 0; i < sizes[c]; i++) s_a[i] = s_b[i];
        }
        ramsyscall_printf("MDEC slow reads, arm %d: %d of %d words wrong by CPU, %d by DMA1\n", c, cpu, sizes[c], dma);
        if (c == 3) cester_assert_int_eq(0, cpu);
        cester_assert_int_eq(0, dma);
    }
)
