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

// The GTE command numbers without a name (bits 0-5). None of them is a no-op,
// and none raises an exception.
//
// The numbers right after a command start the same command some steps later:
// they are shorter by those steps, and what the skipped steps would have worked
// out is left from the commands that ran before. So the results depend on those
// too, and every case runs the same list of commands first.

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#include "common/hardware/cop2.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
#define T2_VALUE (*(volatile uint32_t *)0xbf801120)
#define T2_MODE (*(volatile uint32_t *)0xbf801124)
#define CMD 0x4a080000u  // sf=1, lm=0
#define RTPS (CMD | 0x01)
#define NCLIP (CMD | 0x06)
#define NCCS (CMD | 0x1b)

    struct State { uint32_t data[32], ctrl[32]; };
    static const struct State s_sets[2] = {
        {{0x08000600, 0x00000a00, 0x04000500, 0x00000900, 0x03000700, 0x00000b00, 0x80406020, 0x00000123,
          0x00000450, 0x00000340, 0x00000230, 0x00000120, 0x00200010, 0x00400030, 0x00600050, 0x00600050,
          0x00000111, 0x00000222, 0x00000333, 0x00000444, 0x10203040, 0x50607080, 0x80402010, 0x00000000,
          0x00000abc, 0x00001bcd, 0x00002cde, 0x00003def, 0x00000000, 0x00000000, 0x12345678, 0x00000000},
         {0x01230800, 0x02340345, 0x08000456, 0x05670678, 0x00000789, 0x00000010, 0x00000020, 0x00000400,
          0x07ff0111, 0x02220333, 0x04440555, 0x06660777, 0x00000888, 0x00000100, 0x00000200, 0x00000300,
          0x08000123, 0x02340345, 0x04560567, 0x06780789, 0x0000089a, 0x00000080, 0x00000040, 0x00000020,
          0x00a00000, 0x00780000, 0x000000c8, 0xfffff000, 0x00140000, 0x00000155, 0x00000100, 0x00000000}},
        {{0xf8001600, 0xfffffa00, 0x1400f500, 0x00000e00, 0xf3000700, 0x00000300, 0x31c0a0e0, 0x00007123,
          0xfffff450, 0x00001340, 0xffffe230, 0x00001120, 0xff20f010, 0x0040ff30, 0x01600150, 0x01600150,
          0x00001111, 0x00000022, 0x00005333, 0x00000944, 0x9f203040, 0xa0607080, 0xb0402010, 0x00000000,
          0xfff00abc, 0x07001bcd, 0xffff2cde, 0x00083def, 0x00000000, 0x00000000, 0x00005678, 0x00000000},
         {0xf1230c00, 0x0234f345, 0xf8000456, 0x0567f678, 0x00001789, 0x00012010, 0xffff0020, 0x00001400,
          0xf7ff0111, 0x0222f333, 0x0444f555, 0x06660777, 0xfffff888, 0xfff80100, 0x00000200, 0x00030300,
          0xf8000123, 0x0234f345, 0x0456f567, 0x06780789, 0x0000189a, 0x00002080, 0xfffff040, 0x00000020,
          0xffa00000, 0x00780000, 0x000002c8, 0xffffe000, 0x01400000, 0x00000555, 0x00000400, 0x00000000}}};

    static uint32_t s_code[160] __attribute__((aligned(1024)));
    static uint32_t s_sr;

#define EACH(M) M(0) M(1) M(2) M(3) M(4) M(5) M(6) M(7) M(8) M(9) M(10) M(11) M(12) M(13) M(14) M(15) \
    M(16) M(17) M(18) M(19) M(20) M(21) M(22) M(23) M(24) M(25) M(26) M(27) M(28) M(29) M(30) M(31)
#define PUT_CTRL(i) __asm__ volatile("ctc2 %0, $" #i "\nnop\nnop" : : "r"(s->ctrl[i]));
// SXYP moves the FIFO, IRGB writes IR1 to IR3, the others are read only
#define PUT_DATA(i) if (i != 15 && i != 28 && i != 29 && i != 31) __asm__ volatile("mtc2 %0, $" #i "\nnop\nnop" : : "r"(s->data[i]));
#define GET_CTRL(i) __asm__ volatile("cfc2 %0, $" #i "\nnop\nnop" : "=r"(v)); s->ctrl[i] = v;
#define GET_DATA(i) __asm__ volatile("mfc2 %0, $" #i "\nnop\nnop" : "=r"(v)); s->data[i] = v;
    static void put(const struct State * s) { EACH(PUT_CTRL) EACH(PUT_DATA) }
    static void get(struct State * s) { uint32_t v; EACH(GET_CTRL) EACH(GET_DATA) }

    static const uint8_t s_names[22] = {0x01, 0x06, 0x0c, 0x10, 0x11, 0x12, 0x13, 0x14, 0x16, 0x1b, 0x1c,
                                        0x1e, 0x20, 0x28, 0x29, 0x2a, 0x2d, 0x2e, 0x30, 0x3d, 0x3e, 0x3f};

    static volatile uint32_t * uncached(uint32_t * p) { return (volatile uint32_t *)((uint32_t)p | 0xa0000000u); }

    // Runs all named commands and then `before`, so that nothing older is left
    // in the GTE, loads the registers again and runs `command`.
    static void run(const struct State * in, uint32_t before, uint32_t command, struct State * out) {
        volatile uint32_t * code = uncached(s_code);
        unsigned n = 0;
        code[n++] = command;
        for (unsigned i = 0; i < 48; i++) code[n++] = 0;
        code[n++] = 0x03e00008;  // jr ra
        code[n++] = 0;
        unsigned first = n;
        for (unsigned i = 0; i < 22; i++) code[n++] = CMD | s_names[i];
        code[n++] = before;
        for (unsigned i = 0; i < 48; i++) code[n++] = 0;
        code[n++] = 0x03e00008;
        code[n++] = 0;
        syscall_flushCache();
        put(in);
        ((void (*)(void))(s_code + first))();
        put(in);
        ((void (*)(void))s_code)();
        get(out);
    }

    // Cycles from the command to the end of an mfc2 right behind it, in a second
    // pass, from the i-cache. An RTPS has ended well before it.
    static unsigned cycles(uint32_t command) {
        volatile uint32_t * code = uncached(s_code);
        unsigned n = 0;
        code[n++] = RTPS;
        for (unsigned i = 0; i < 24; i++) code[n++] = 0;
        code[n++] = 0x8c820000;  // lw v0, 0(a0)
        code[n++] = 0;
        code[n++] = command;
        code[n++] = 0x48034800;  // mfc2 v1, $9
        code[n++] = 0x8c830000;  // lw v1, 0(a0)
        code[n++] = 0;
        code[n++] = 0x03e00008;
        code[n++] = 0x00621023;  // subu v0, v1, v0
        syscall_flushCache();
        T2_MODE = 0;
        unsigned (*timed)(volatile uint32_t *) = (unsigned (*)(volatile uint32_t *))s_code;
        timed(&T2_VALUE);
        return timed(&T2_VALUE) & 0xffff;
    }

    static uint32_t hash(const struct State * s) {
        uint32_t h = 0;
        for (unsigned i = 0; i < 32; i++) h = h * 0x01000193 + s->data[i];
        for (unsigned i = 0; i < 32; i++) h = h * 0x01000193 + s->ctrl[i];
        return h;
    }
    static unsigned differences(const struct State * a, const struct State * b) {
        unsigned n = 0;
        for (unsigned i = 0; i < 32; i++) n += (a->data[i] != b->data[i]) + (a->ctrl[i] != b->ctrl[i]);
        return n;
    }
    static struct State s_a, s_b;

    // Cycles, and the hash of all registers after the command, for both sets.
    struct Command { uint8_t number, cycles; uint32_t hash[2]; };
    enum { NAMED = 22, UNNAMED = 42 };
    static const struct Command s_named[NAMED] = {
        {0x01, 15, {0xff42c896, 0x235f7d39}}, {0x06, 8, {0x86bca10b, 0xac5936ed}},
        {0x0c, 6, {0x6fb71a3b, 0x4678fcb7}}, {0x10, 8, {0x355c0d5a, 0x353ea116}}, {0x11, 8, {0x156c0f2b, 0x0fd7d394}},
        {0x12, 8, {0x0af5b94d, 0xab9a79ce}}, {0x13, 19, {0x199caaeb, 0x3cb8e34d}},
        {0x14, 13, {0x1229ca14, 0x1c67415d}}, {0x16, 44, {0xb0fbd4ca, 0x568fba1f}},
        {0x1b, 17, {0xa8936508, 0x80432767}}, {0x1c, 11, {0x0ce1f840, 0x50157803}},
        {0x1e, 14, {0x08d02934, 0x057d64eb}}, {0x20, 30, {0x17f93481, 0xf4adcec2}},
        {0x28, 5, {0x3e4da2ff, 0xa86f5fe5}}, {0x29, 8, {0x76424bfd, 0x23dd4ad1}},
        {0x2a, 17, {0x887ea757, 0xca6b5353}}, {0x2d, 5, {0x35060213, 0xf0c41724}},
        {0x2e, 6, {0xd0ab9fb2, 0xea313254}}, {0x30, 23, {0x32aa3c6e, 0x6ebdfc30}},
        {0x3d, 5, {0x63852935, 0x58549425}}, {0x3e, 5, {0x4adaedcc, 0x607f0203}},
        {0x3f, 39, {0xe5395fed, 0xf8287033}},};
    static const struct Command s_unnamed[UNNAMED] = {
        {0x00, 16, {0xff42c896, 0x235f7d39}}, {0x02, 13, {0x1e481bc4, 0x54df71bc}},
        {0x03, 12, {0x726d3b2d, 0x2b31e6f6}}, {0x04, 5, {0xf6a83573, 0x9ce6673d}},
        {0x05, 18, {0xa21d5df9, 0x362be1a5}}, {0x07, 7, {0x94b4e938, 0xf93f59f5}},
        {0x08, 6, {0x26604338, 0x65516df5}}, {0x09, 5, {0x93bf7538, 0x93aed7f5}},
        {0x0a, 19, {0xa21d5df9, 0x362be1a5}}, {0x0b, 18, {0xa21d5df9, 0x362be1a5}},
        {0x0d, 5, {0x44bafb1d, 0xe9505662}}, {0x0e, 19, {0xa21d5df9, 0x366be1a5}},
        {0x0f, 18, {0xa21d5df9, 0x362be1a5}}, {0x15, 8, {0x199caaeb, 0x3cb8e34d}},
        {0x17, 31, {0x5941d1ca, 0x9cfc174d}}, {0x18, 17, {0xc80a7c42, 0x8a0d12c1}},
        {0x19, 13, {0x61815cee, 0xac0cde71}}, {0x1a, 8, {0x76424bfd, 0x23dd4ad1}},
        {0x1d, 5, {0xa8936508, 0xff032767}}, {0x1f, 8, {0xd08c916e, 0xf586537b}},
        {0x21, 17, {0x013e2b12, 0xf4789db1}}, {0x22, 15, {0xc529223e, 0xf4789db1}},
        {0x23, 14, {0x69eec725, 0xbed1a371}}, {0x24, 12, {0xd0c87f15, 0x7ab35b61}},
        {0x25, 8, {0x2644c597, 0xfbe506c1}}, {0x26, 6, {0x0b018adf, 0x8941f9b5}}, {0x27, 5, {0xce4d482a, 0xce16e129}},
        {0x2b, 13, {0x61b39486, 0x2c3d5913}}, {0x2c, 8, {0x11cecb36, 0xb666d693}},
        {0x2f, 18, {0x1adf5098, 0xeeb84ae2}}, {0x31, 22, {0x94c8ed12, 0x6efdfc30}},
        {0x32, 20, {0xdaf2c5df, 0xf97321bb}}, {0x33, 19, {0xf21b5068, 0xd6439449}},
        {0x34, 17, {0x3fedfbed, 0xb8e4cb62}}, {0x35, 16, {0xf1a20df4, 0xb5395eb3}},
        {0x36, 14, {0xebcdd77a, 0xa2f26c74}}, {0x37, 13, {0x03e27478, 0xe29f0352}},
        {0x38, 11, {0x9bd61fa8, 0x0687a5a0}}, {0x39, 7, {0x3ea2b4ac, 0xa6c84f9a}},
        {0x3a, 6, {0x8962e0e6, 0x619fc20a}}, {0x3b, 5, {0xf6a83573, 0x9ce6673d}},
        {0x3c, 18, {0xa21d5df9, 0x362be1a5}},};
)

CESTER_BEFORE_ALL(unused_commands,
    __asm__ volatile("mfc0 %0, $12\nnop" : "=r"(s_sr));
    __asm__ volatile("mtc0 %0, $12\nnop\nnop\nnop" : : "r"((s_sr | 0x40000000) & ~1u));
)

CESTER_AFTER_ALL(unused_commands,
    __asm__ volatile("mtc0 %0, $12\nnop\nnop\nnop" : : "r"(s_sr));
)

// The named commands, as a control: their results do not depend on the command
// before them.
CESTER_TEST(named_commands, unused_commands,
    static const uint32_t before[3] = {RTPS, NCLIP, NCCS};
    unsigned bad = 0;
    for (unsigned i = 0; i < NAMED; i++) for (unsigned set = 0; set < 2; set++) for (unsigned b = 0; b < 3; b++) {
        run(&s_sets[set], before[b], CMD | s_named[i].number, &s_a);
        uint32_t h = hash(&s_a);
        if (h == s_named[i].hash[set]) continue;
        bad++;
        ramsyscall_printf("  %02x, set %d, after %08x: %08x, expected %08x\n", s_named[i].number, set, before[b], h, s_named[i].hash[set]);
    }
    cester_assert_uint_eq(0, bad);
)

// Set 0 runs after RTPS, set 1 after NCCS. The second time is in reverse order,
// to show that nothing is left from the run before.
CESTER_MAYBE_TEST(unnamed_commands, unused_commands,
    unsigned bad = 0;
    for (unsigned n = 0; n < 2 * UNNAMED; n++) for (unsigned set = 0; set < 2; set++) {
        unsigned i = n < UNNAMED ? n : 2 * UNNAMED - 1 - n;
        run(&s_sets[set], set ? NCCS : RTPS, CMD | s_unnamed[i].number, &s_a);
        uint32_t h = hash(&s_a);
        if (h == s_unnamed[i].hash[set]) continue;
        bad++;
        ramsyscall_printf("  %02x, set %d: %08x, expected %08x\n", s_unnamed[i].number, set, h, s_unnamed[i].hash[set]);
    }
    cester_assert_uint_eq(42, UNNAMED);
    cester_assert_uint_eq(0, bad);
)

// The numbers behind a command get shorter one by one.
CESTER_MAYBE_TEST(times, unused_commands,
    unsigned bad = 0;
    unsigned idle = cycles(0);
    for (unsigned i = 0; i < NAMED + UNNAMED; i++) {
        const struct Command * c = i < NAMED ? &s_named[i] : &s_unnamed[i - NAMED];
        // 3 cycles of every command run while the first timer read ends
        unsigned t = cycles(CMD | c->number) - idle + 3;
        if (t == c->cycles) continue;
        bad++;
        ramsyscall_printf("  %02x: %d cycles, expected %d\n", c->number, t, c->cycles);
    }
    ramsyscall_printf("  a nop takes %d cycles between the timer reads\n", idle);
    cester_assert_uint_eq(0, bad);
)

// Number 00h gives what RTPS gives, one cycle later. 07h to 09h only write
// MAC0: NCLIP with more and more of its products missing. The rest of them
// is still in the GTE when NCLIP itself ran before, on other registers.
CESTER_MAYBE_TEST(rtps_and_nclip, unused_commands,
    for (unsigned set = 0; set < 2; set++) {
        run(&s_sets[set], NCLIP, RTPS, &s_a);
        run(&s_sets[set], NCLIP, CMD, &s_b);
        cester_assert_uint_eq(0, differences(&s_a, &s_b));
        run(&s_sets[set], RTPS, 0, &s_a);
        for (unsigned f = 7; f < 10; f++) {
            run(&s_sets[set], RTPS, CMD | f, &s_b);
            cester_assert_uint_eq(1, differences(&s_a, &s_b));
            cester_assert_uint_ne(s_a.data[24], s_b.data[24]);
        }
    }
)
