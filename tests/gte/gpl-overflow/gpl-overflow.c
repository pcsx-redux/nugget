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

// The overflow flags of GPL, FLAG bits 30..28 (positive) and 27..25 (negative).
//
// GPL adds IR0*IRn to MACn SHL (sf*12) with 44 bits. MACn SHL 12 always fits,
// so with sf=1 only the addition can leave the 44 bits, and only when MACn is
// near the end of its range. With sf=0 the sum is far too small for the flags,
// also when it leaves the 32 bits of MACn.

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
    struct Vector {
        int32_t mac[3];
        int16_t ir0;
        int16_t ir[3];
    };

    struct Result {
        int32_t mac[3];
        int32_t ir[3];
        uint32_t rgb;
        uint32_t flag;
    };

    #define OVERFLOW_POSITIVE(i) (1u << (30 - (i)))
    #define OVERFLOW_NEGATIVE(i) (1u << (27 - (i)))
    #define OVERFLOWS 0x7e000000u

    // op is a constant for each of the four forms.
    #define RUN_FORM(op) cop2_cmd(op); break;

    static struct Result run(const struct Vector *v, int sf, int lm) {
        struct Result r;
        cop2_put(25, v->mac[0]);
        cop2_put(26, v->mac[1]);
        cop2_put(27, v->mac[2]);
        cop2_put(8, v->ir0);
        cop2_put(9, v->ir[0]);
        cop2_put(10, v->ir[1]);
        cop2_put(11, v->ir[2]);
        cop2_put(6, 0x55000000);
        switch (sf * 2 + lm) {
            case 0: RUN_FORM(COP2_GPL(0, 0))
            case 1: RUN_FORM(COP2_GPL(0, 1))
            case 2: RUN_FORM(COP2_GPL(1, 0))
            case 3: RUN_FORM(COP2_GPL(1, 1))
        }
        cop2_get(25, r.mac[0]);
        cop2_get(26, r.mac[1]);
        cop2_get(27, r.mac[2]);
        cop2_get(9, r.ir[0]);
        cop2_get(10, r.ir[1]);
        cop2_get(11, r.ir[2]);
        cop2_get(22, r.rgb);
        cop2_getc(31, r.flag);
        return r;
    }

    // What GPL does, in 64 bit arithmetic.
    static struct Result model(const struct Vector *v, int sf, int lm) {
        struct Result r;
        int i;
        r.rgb = 0x55000000;
        r.flag = 0;
        for (i = 0; i < 3; i++) {
            int64_t sum = (int64_t)v->mac[i] * (sf ? 4096 : 1) + (int32_t)v->ir0 * v->ir[i];
            int32_t low = lm ? 0 : -0x8000;
            int32_t color;
            if (sum > 0x7ffffffffffLL) r.flag |= OVERFLOW_POSITIVE(i);
            if (sum < -0x80000000000LL) r.flag |= OVERFLOW_NEGATIVE(i);
            // The saturation looks at the 32 bits that end up in MACn.
            if (sf) sum >>= 12;
            r.mac[i] = (int32_t)sum;
            r.ir[i] = r.mac[i];
            if (r.mac[i] > 0x7fff) r.ir[i] = 0x7fff;
            if (r.mac[i] < low) r.ir[i] = low;
            if (r.ir[i] != r.mac[i]) r.flag |= 1u << (24 - i);
            color = r.mac[i] >> 4;
            if (color < 0) color = 0;
            if (color > 0xff) color = 0xff;
            if (color != r.mac[i] >> 4) r.flag |= 1u << (21 - i);
            r.rgb |= (uint32_t)color << (8 * i);
        }
        if (r.flag & 0x7f87e000) r.flag |= 0x80000000;
        return r;
    }

    static int same(const struct Result *a, const struct Result *b) {
        int i;
        for (i = 0; i < 3; i++) {
            if (a->mac[i] != b->mac[i] || a->ir[i] != b->ir[i]) return 0;
        }
        return a->rgb == b->rgb && a->flag == b->flag;
    }

    static void print(const char *what, const struct Result *r) {
        ramsyscall_printf("  %s MAC %08x %08x %08x IR %04x %04x %04x RGB %08x FLAG %08x\n", what, r->mac[0], r->mac[1],
                          r->mac[2], r->ir[0] & 0xffff, r->ir[1] & 0xffff, r->ir[2] & 0xffff, r->rgb, r->flag);
    }

    static uint32_t s_seed;
    static uint32_t rnd(void) {
        s_seed ^= s_seed << 13;
        s_seed ^= s_seed >> 17;
        s_seed ^= s_seed << 5;
        return s_seed;
    }

    // Half of the MAC values are close enough to the ends of the range for a
    // product to push them over, the others are anything.
    static int32_t randomMac(void) {
        uint32_t offset = rnd() & 0x3ffff;
        switch (rnd() & 3) {
            case 0: return 0x7fffffff - offset;
            case 1: return 0x80000000 + offset;
        }
        return rnd();
    }

    struct Edge {
        int32_t mac;
        int16_t ir0;
        int16_t ir;
        uint32_t overflow;  // as for MAC1, with sf=1
    };
    static const struct Edge s_edges[] = {
        // The largest MAC has room for a product of 0fffh, the smallest for none.
        {0x7fffffff, 0x0001, 0x0fff, 0},
        {0x7fffffff, 0x0001, 0x1000, OVERFLOW_POSITIVE(0)},
        {0x7fffffff, 0x0000, 0x7fff, 0},
        {0x7fffffff, 0x1000, -1, 0},
        {0x80000000, 0x0001, 0, 0},
        {0x80000000, 0x0001, -1, OVERFLOW_NEGATIVE(0)},
        {0x80000000, 0x1000, 0x7fff, 0},
        {0x80000001, 0x1000, -1, 0},
        {0x80000001, 0x1000, -2, OVERFLOW_NEGATIVE(0)},
        // The largest products, 3fff0001h, 40000000h and -3fff8000h.
        {0x7fffc000, 0x7fff, 0x7fff, OVERFLOW_POSITIVE(0)},
        {0x7ffc0010, 0x7fff, 0x7fff, OVERFLOW_POSITIVE(0)},
        {0x7ffc000f, 0x7fff, 0x7fff, 0},
        {0x7ffc0000, -0x8000, -0x8000, OVERFLOW_POSITIVE(0)},
        {0x7ffbffff, -0x8000, -0x8000, 0},
        {0x8003fff7, 0x7fff, -0x8000, OVERFLOW_NEGATIVE(0)},
        {0x8003fff8, 0x7fff, -0x8000, 0},
        // Far from the ends.
        {0x40000000, 0x7fff, 0x7fff, 0},
        {0xc0000000, 0x7fff, -0x8000, 0},
    };
)

CESTER_BEFORE_ALL(gpl_overflow,
    uint32_t sr;
    __asm__ volatile("mfc0 %0, $12" : "=r"(sr));
    __asm__ volatile("mtc0 %0, $12; nop; nop" : : "r"(sr | 0x40000000));
)

// Every edge case on MAC1, then on MAC2 and MAC3, with the other two at zero.
CESTER_TEST(edges, gpl_overflow,
    unsigned n;
    int i;
    int sf;
    for (n = 0; n < sizeof(s_edges) / sizeof(s_edges[0]); n++) {
        const struct Edge *e = &s_edges[n];
        for (sf = 1; sf >= 0; sf--) {
            for (i = 0; i < 3; i++) {
                struct Vector v = {{0, 0, 0}, e->ir0, {0, 0, 0}};
                struct Result r;
                v.mac[i] = e->mac;
                v.ir[i] = e->ir;
                r = run(&v, sf, 0);
                if (i == 0) {
                    ramsyscall_printf("MAC %08x IR0 %04x IR %04x sf=%d", e->mac, e->ir0 & 0xffff, e->ir & 0xffff, sf);
                    print("", &r);
                }
                cester_assert_uint_eq(sf ? e->overflow >> i : 0, r.flag & OVERFLOWS);
            }
        }
    }
)

// All registers and flags over random input, against the model.
CESTER_TEST(random_input, gpl_overflow,
    int form;
    s_seed = 0x2545f491;
    for (form = 0; form < 4; form++) {
        int sf = form >> 1;
        int lm = form & 1;
        int different = 0;
        int wraps = 0;
        int seen[6] = {0, 0, 0, 0, 0, 0};
        int n;
        int i;
        for (n = 0; n < 20000; n++) {
            struct Vector v;
            struct Result got;
            struct Result expected;
            for (i = 0; i < 3; i++) v.mac[i] = randomMac();
            v.ir0 = rnd() >> 16;
            for (i = 0; i < 3; i++) v.ir[i] = rnd() >> 16;
            expected = model(&v, sf, lm);
            got = run(&v, sf, lm);
            for (i = 0; i < 6; i++) seen[i] += (got.flag >> (30 - i)) & 1;
            for (i = 0; i < 3; i++) {
                int32_t product = (int32_t)v.ir0 * v.ir[i];
                // Without the shift the sum can leave the 32 bits.
                if (!sf && (product < 0) == (v.mac[i] < 0) && (got.mac[i] < 0) != (v.mac[i] < 0)) wraps++;
            }
            if (!same(&got, &expected) && different++ < 6) {
                ramsyscall_printf("MAC %08x %08x %08x IR0 %04x IR %04x %04x %04x sf=%d lm=%d\n", v.mac[0], v.mac[1],
                                  v.mac[2], v.ir0 & 0xffff, v.ir[0] & 0xffff, v.ir[1] & 0xffff, v.ir[2] & 0xffff, sf, lm);
                print("got     ", &got);
                print("expected", &expected);
            }
        }
        ramsyscall_printf("sf=%d lm=%d: %d different, bits 30..25 set %d %d %d %d %d %d times, 32 bit wraps %d\n", sf, lm,
                          different, seen[0], seen[1], seen[2], seen[3], seen[4], seen[5], wraps);
        cester_assert_int_eq(0, different);
        for (i = 0; i < 6; i++) {
            if (sf) {
                cester_assert_int_gt(seen[i], 500);
            } else {
                cester_assert_int_eq(0, seen[i]);
            }
        }
        if (!sf) cester_assert_int_gt(wraps, 500);
    }
)
