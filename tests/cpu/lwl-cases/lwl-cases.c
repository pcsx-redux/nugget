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

#include <stdint.h>

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

#define INIT 0xaabbccddu
#define DECL_LD(n) uint32_t n(volatile uint32_t *, uint32_t)
#define DECL_ST(n) void n(volatile uint32_t *, uint32_t)

// Every addr&3 case of LWL, LWR, SWL and SWR, on main RAM and on the
// scratchpad. Word 0 holds 44332211h (bytes 11 22 33 44 at +0..+3), word 1
// 88776655h, word 2 0F1E2D3Ch. The register starts at AABBCCDDh. The expected
// values were read on consoles, see RESULTS.md.

// clang-format off

CESTER_BODY(
typedef uint32_t (*ld_fn)(volatile uint32_t *, uint32_t);
typedef void (*st_fn)(volatile uint32_t *, uint32_t);

DECL_LD(ld_lwl0);
DECL_LD(ld_lwl1);
DECL_LD(ld_lwl2);
DECL_LD(ld_lwl3);
DECL_LD(ld_lwr0);
DECL_LD(ld_lwr1);
DECL_LD(ld_lwr2);
DECL_LD(ld_lwr3);
DECL_ST(st_swl0);
DECL_ST(st_swl1);
DECL_ST(st_swl2);
DECL_ST(st_swl3);
DECL_ST(st_swr0);
DECL_ST(st_swr1);
DECL_ST(st_swr2);
DECL_ST(st_swr3);
DECL_LD(pair_lr0);
DECL_LD(pair_lr1);
DECL_LD(pair_lr2);
DECL_LD(pair_lr3);
DECL_LD(pair_rl0);
DECL_LD(pair_rl1);
DECL_LD(pair_rl2);
DECL_LD(pair_rl3);
DECL_LD(pair_nd0);
DECL_LD(pair_nd1);
DECL_LD(pair_nd2);
DECL_LD(pair_nd3);
uint32_t decoder_merge(uint32_t code, uint32_t base, uint32_t value, uint32_t old);

DECL_LD(lw_lwl1);
DECL_LD(lw_lwr1);
DECL_LD(lw_lwl2);
DECL_LD(lw_lwr2);

static const ld_fn s_lwl[4] = {ld_lwl0, ld_lwl1, ld_lwl2, ld_lwl3};
static const ld_fn s_lwr[4] = {ld_lwr0, ld_lwr1, ld_lwr2, ld_lwr3};
static const st_fn s_swl[4] = {st_swl0, st_swl1, st_swl2, st_swl3};
static const st_fn s_swr[4] = {st_swr0, st_swr1, st_swr2, st_swr3};
static const ld_fn s_plr[4] = {pair_lr0, pair_lr1, pair_lr2, pair_lr3};
static const ld_fn s_prl[4] = {pair_rl0, pair_rl1, pair_rl2, pair_rl3};
static const ld_fn s_pnd[4] = {pair_nd0, pair_nd1, pair_nd2, pair_nd3};

static volatile uint32_t s_ram[4] __attribute__((aligned(16)));

static void fill(volatile uint32_t *b) {
    b[0] = 0x44332211u;
    b[1] = 0x88776655u;
    b[2] = 0x0f1e2d3cu;
    b[3] = 0;
}

static volatile uint32_t *const s_scratchpad = (volatile uint32_t *)0x1f800100;

static uint32_t load(ld_fn fn, volatile uint32_t *b) {
    fill(b);
    return fn(b, INIT);
}

static uint32_t store(st_fn fn, volatile uint32_t *b, int word) {
    fill(b);
    fn(b, INIT);
    return b[word];
}
)

CESTER_TEST(lwl_ram, test_instance,
    cester_assert_uint_eq(0x11bbccdd, load(s_lwl[0], s_ram));
    cester_assert_uint_eq(0x2211ccdd, load(s_lwl[1], s_ram));
    cester_assert_uint_eq(0x332211dd, load(s_lwl[2], s_ram));
    cester_assert_uint_eq(0x44332211, load(s_lwl[3], s_ram));
)

CESTER_TEST(lwr_ram, test_instance,
    cester_assert_uint_eq(0x44332211, load(s_lwr[0], s_ram));
    cester_assert_uint_eq(0xaa443322, load(s_lwr[1], s_ram));
    cester_assert_uint_eq(0xaabb4433, load(s_lwr[2], s_ram));
    cester_assert_uint_eq(0xaabbcc44, load(s_lwr[3], s_ram));
)

CESTER_TEST(swl_ram, test_instance,
    cester_assert_uint_eq(0x443322aa, store(s_swl[0], s_ram, 0));
    cester_assert_uint_eq(0x88776655, store(s_swl[0], s_ram, 1));
    cester_assert_uint_eq(0x4433aabb, store(s_swl[1], s_ram, 0));
    cester_assert_uint_eq(0x88776655, store(s_swl[1], s_ram, 1));
    cester_assert_uint_eq(0x44aabbcc, store(s_swl[2], s_ram, 0));
    cester_assert_uint_eq(0x88776655, store(s_swl[2], s_ram, 1));
    cester_assert_uint_eq(0xaabbccdd, store(s_swl[3], s_ram, 0));
    cester_assert_uint_eq(0x88776655, store(s_swl[3], s_ram, 1));
)

CESTER_TEST(swr_ram, test_instance,
    cester_assert_uint_eq(0xaabbccdd, store(s_swr[0], s_ram, 0));
    cester_assert_uint_eq(0x88776655, store(s_swr[0], s_ram, 1));
    cester_assert_uint_eq(0xbbccdd11, store(s_swr[1], s_ram, 0));
    cester_assert_uint_eq(0x88776655, store(s_swr[1], s_ram, 1));
    cester_assert_uint_eq(0xccdd2211, store(s_swr[2], s_ram, 0));
    cester_assert_uint_eq(0x88776655, store(s_swr[2], s_ram, 1));
    cester_assert_uint_eq(0xdd332211, store(s_swr[3], s_ram, 0));
    cester_assert_uint_eq(0x88776655, store(s_swr[3], s_ram, 1));
)

// lwl 3+k and lwr k with no slot between them, in either order.
CESTER_TEST(pair_ram, test_instance,
    cester_assert_uint_eq(0x44332211, load(s_plr[0], s_ram));
    cester_assert_uint_eq(0x44332211, load(s_prl[0], s_ram));
    cester_assert_uint_eq(0x55443322, load(s_plr[1], s_ram));
    cester_assert_uint_eq(0x55443322, load(s_prl[1], s_ram));
    cester_assert_uint_eq(0x66554433, load(s_plr[2], s_ram));
    cester_assert_uint_eq(0x66554433, load(s_prl[2], s_ram));
    cester_assert_uint_eq(0x77665544, load(s_plr[3], s_ram));
    cester_assert_uint_eq(0x77665544, load(s_prl[3], s_ram));
)

// Read in the slot right after the pair: still the value from before both.
CESTER_TEST(pair_delay_slot_ram, test_instance,
    cester_assert_uint_eq(0xaabbccdd, load(s_pnd[0], s_ram));
    cester_assert_uint_eq(0xaabbccdd, load(s_pnd[1], s_ram));
    cester_assert_uint_eq(0xaabbccdd, load(s_pnd[2], s_ram));
    cester_assert_uint_eq(0xaabbccdd, load(s_pnd[3], s_ram));
)

// Right after a lw of word 2 into the same register: merges into what it loads.
CESTER_TEST(after_lw_ram, test_instance,
    cester_assert_uint_eq(0x22112d3c, load(lw_lwl1, s_ram));
    cester_assert_uint_eq(0x0f443322, load(lw_lwr1, s_ram));
    cester_assert_uint_eq(0x3322113c, load(lw_lwl2, s_ram));
    cester_assert_uint_eq(0x0f1e4433, load(lw_lwr2, s_ram));
)

CESTER_TEST(lwl_scratchpad, test_instance,
    cester_assert_uint_eq(0x11bbccdd, load(s_lwl[0], s_scratchpad));
    cester_assert_uint_eq(0x2211ccdd, load(s_lwl[1], s_scratchpad));
    cester_assert_uint_eq(0x332211dd, load(s_lwl[2], s_scratchpad));
    cester_assert_uint_eq(0x44332211, load(s_lwl[3], s_scratchpad));
)

CESTER_TEST(lwr_scratchpad, test_instance,
    cester_assert_uint_eq(0x44332211, load(s_lwr[0], s_scratchpad));
    cester_assert_uint_eq(0xaa443322, load(s_lwr[1], s_scratchpad));
    cester_assert_uint_eq(0xaabb4433, load(s_lwr[2], s_scratchpad));
    cester_assert_uint_eq(0xaabbcc44, load(s_lwr[3], s_scratchpad));
)

CESTER_TEST(swl_scratchpad, test_instance,
    cester_assert_uint_eq(0x443322aa, store(s_swl[0], s_scratchpad, 0));
    cester_assert_uint_eq(0x88776655, store(s_swl[0], s_scratchpad, 1));
    cester_assert_uint_eq(0x4433aabb, store(s_swl[1], s_scratchpad, 0));
    cester_assert_uint_eq(0x88776655, store(s_swl[1], s_scratchpad, 1));
    cester_assert_uint_eq(0x44aabbcc, store(s_swl[2], s_scratchpad, 0));
    cester_assert_uint_eq(0x88776655, store(s_swl[2], s_scratchpad, 1));
    cester_assert_uint_eq(0xaabbccdd, store(s_swl[3], s_scratchpad, 0));
    cester_assert_uint_eq(0x88776655, store(s_swl[3], s_scratchpad, 1));
)

CESTER_TEST(swr_scratchpad, test_instance,
    cester_assert_uint_eq(0xaabbccdd, store(s_swr[0], s_scratchpad, 0));
    cester_assert_uint_eq(0x88776655, store(s_swr[0], s_scratchpad, 1));
    cester_assert_uint_eq(0xbbccdd11, store(s_swr[1], s_scratchpad, 0));
    cester_assert_uint_eq(0x88776655, store(s_swr[1], s_scratchpad, 1));
    cester_assert_uint_eq(0xccdd2211, store(s_swr[2], s_scratchpad, 0));
    cester_assert_uint_eq(0x88776655, store(s_swr[2], s_scratchpad, 1));
    cester_assert_uint_eq(0xdd332211, store(s_swr[3], s_scratchpad, 0));
    cester_assert_uint_eq(0x88776655, store(s_swr[3], s_scratchpad, 1));
)

// lwl 3+k and lwr k with no slot between them, in either order.
CESTER_TEST(pair_scratchpad, test_instance,
    cester_assert_uint_eq(0x44332211, load(s_plr[0], s_scratchpad));
    cester_assert_uint_eq(0x44332211, load(s_prl[0], s_scratchpad));
    cester_assert_uint_eq(0x55443322, load(s_plr[1], s_scratchpad));
    cester_assert_uint_eq(0x55443322, load(s_prl[1], s_scratchpad));
    cester_assert_uint_eq(0x66554433, load(s_plr[2], s_scratchpad));
    cester_assert_uint_eq(0x66554433, load(s_prl[2], s_scratchpad));
    cester_assert_uint_eq(0x77665544, load(s_plr[3], s_scratchpad));
    cester_assert_uint_eq(0x77665544, load(s_prl[3], s_scratchpad));
)

// Read in the slot right after the pair: still the value from before both.
CESTER_TEST(pair_delay_slot_scratchpad, test_instance,
    cester_assert_uint_eq(0xaabbccdd, load(s_pnd[0], s_scratchpad));
    cester_assert_uint_eq(0xaabbccdd, load(s_pnd[1], s_scratchpad));
    cester_assert_uint_eq(0xaabbccdd, load(s_pnd[2], s_scratchpad));
    cester_assert_uint_eq(0xaabbccdd, load(s_pnd[3], s_scratchpad));
)

// Right after a lw of word 2 into the same register: merges into what it loads.
CESTER_TEST(after_lw_scratchpad, test_instance,
    cester_assert_uint_eq(0x22112d3c, load(lw_lwl1, s_scratchpad));
    cester_assert_uint_eq(0x0f443322, load(lw_lwr1, s_scratchpad));
    cester_assert_uint_eq(0x3322113c, load(lw_lwl2, s_scratchpad));
    cester_assert_uint_eq(0x0f1e4433, load(lw_lwr2, s_scratchpad));
)

// The same stores through common/util/decoder.hh: swl and swr of $a1 at k($a0).
CESTER_TEST(decoder_swl, test_instance,
    cester_assert_uint_eq(0x443322aa, decoder_merge(0xa8850000, 0x80100000, INIT, 0x44332211));
    cester_assert_uint_eq(0x4433aabb, decoder_merge(0xa8850001, 0x80100000, INIT, 0x44332211));
    cester_assert_uint_eq(0x44aabbcc, decoder_merge(0xa8850002, 0x80100000, INIT, 0x44332211));
    cester_assert_uint_eq(0xaabbccdd, decoder_merge(0xa8850003, 0x80100000, INIT, 0x44332211));
)

CESTER_TEST(decoder_swr, test_instance,
    cester_assert_uint_eq(0xaabbccdd, decoder_merge(0xb8850000, 0x80100000, INIT, 0x44332211));
    cester_assert_uint_eq(0xbbccdd11, decoder_merge(0xb8850001, 0x80100000, INIT, 0x44332211));
    cester_assert_uint_eq(0xccdd2211, decoder_merge(0xb8850002, 0x80100000, INIT, 0x44332211));
    cester_assert_uint_eq(0xdd332211, decoder_merge(0xb8850003, 0x80100000, INIT, 0x44332211));
)
