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

// GTE input-register latency probe - lighting family.
// Covers NCCT (this binary's primary focus); the other lighting variants
// (NCS, NCT, NCCS, NCDS, NCDT) are added as additional CESTER_TEST blocks.
//
// See gte-latency-common.h for the probe macro details.

#include "gte-latency-common.h"

// clang-format off

#include "scene-lighting.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

CESTER_BEFORE_ALL(gte_latency_tests,
    gte_enable();
)

// ==========================================================================
// Smoke test: verify the test scene gives the math we expect.
// ==========================================================================
CESTER_TEST(ncct_scene_smoke, gte_latency_tests,
    scene_setup();
    cop2_cmd(COP2_NCCT(1, 1));
    probe_result_t r;
    read_full_state(&r);
    ramsyscall_printf("smoke NCCT: RGB=(0x%08x,0x%08x,0x%08x) MAC=(%d,%d,%d) FLAG=0x%08x\n",
                      r.rgb0, r.rgb1, r.rgb2, r.mac1, r.mac2, r.mac3, r.flag);
    cester_assert_uint_eq(0x00800000, r.rgb0);
    cester_assert_uint_eq(0x00000080, r.rgb1);
    cester_assert_uint_eq(0x00008000, r.rgb2);
    cester_assert_int_eq(0,     r.mac1);
    cester_assert_int_eq(0x800, r.mac2);
    cester_assert_int_eq(0,     r.mac3);
)

// ==========================================================================
// NCCT: vertex registers (data 0..5)
// ==========================================================================
MAKE_DATA_TEST(ncct_vxy0, scene_setup, OP_NCCT_SF1_LM1, 0, CANARY_VXY,  "NCCT VXY0")
MAKE_DATA_TEST(ncct_vz0,  scene_setup, OP_NCCT_SF1_LM1, 1, CANARY_VZ,   "NCCT VZ0")
MAKE_DATA_TEST(ncct_vxy1, scene_setup, OP_NCCT_SF1_LM1, 2, CANARY_VXY,  "NCCT VXY1")
MAKE_DATA_TEST(ncct_vz1,  scene_setup, OP_NCCT_SF1_LM1, 3, CANARY_VZ,   "NCCT VZ1")
MAKE_DATA_TEST(ncct_vxy2, scene_setup, OP_NCCT_SF1_LM1, 4, CANARY_VXY,  "NCCT VXY2")
MAKE_DATA_TEST(ncct_vz2,  scene_setup, OP_NCCT_SF1_LM1, 5, CANARY_VZ,   "NCCT VZ2")
MAKE_DATA_TEST(ncct_rgbc, scene_setup, OP_NCCT_SF1_LM1, 6, CANARY_RGBC, "NCCT RGBC")

// ==========================================================================
// NCCT: light matrix (control 8..12) - the "input" rows that NCCT reads
// ==========================================================================
MAKE_CTRL_TEST(ncct_l11l12, scene_setup, OP_NCCT_SF1_LM1,  8, CANARY_LMAT, "NCCT L11L12")
MAKE_CTRL_TEST(ncct_l13l21, scene_setup, OP_NCCT_SF1_LM1,  9, CANARY_LMAT, "NCCT L13L21")
MAKE_CTRL_TEST(ncct_l22l23, scene_setup, OP_NCCT_SF1_LM1, 10, CANARY_LMAT, "NCCT L22L23")
MAKE_CTRL_TEST(ncct_l31l32, scene_setup, OP_NCCT_SF1_LM1, 11, CANARY_LMAT, "NCCT L31L32")
MAKE_CTRL_TEST(ncct_l33,    scene_setup, OP_NCCT_SF1_LM1, 12, CANARY_LMAT, "NCCT L33")

// ==========================================================================
// NCCT: light color matrix (control 16..20)
// ==========================================================================
MAKE_CTRL_TEST(ncct_lr1lr2, scene_setup, OP_NCCT_SF1_LM1, 16, CANARY_LMAT, "NCCT LR1LR2")
MAKE_CTRL_TEST(ncct_lr3lg1, scene_setup, OP_NCCT_SF1_LM1, 17, CANARY_LMAT, "NCCT LR3LG1")
MAKE_CTRL_TEST(ncct_lg2lg3, scene_setup, OP_NCCT_SF1_LM1, 18, CANARY_LMAT, "NCCT LG2LG3")
MAKE_CTRL_TEST(ncct_lb1lb2, scene_setup, OP_NCCT_SF1_LM1, 19, CANARY_LMAT, "NCCT LB1LB2")
MAKE_CTRL_TEST(ncct_lb3,    scene_setup, OP_NCCT_SF1_LM1, 20, CANARY_LMAT, "NCCT LB3")

// ==========================================================================
// NCCT: background color (control 13..15)
// ==========================================================================
MAKE_CTRL_TEST(ncct_rbk, scene_setup, OP_NCCT_SF1_LM1, 13, CANARY_BK, "NCCT RBK")
MAKE_CTRL_TEST(ncct_gbk, scene_setup, OP_NCCT_SF1_LM1, 14, CANARY_BK, "NCCT GBK")
MAKE_CTRL_TEST(ncct_bbk, scene_setup, OP_NCCT_SF1_LM1, 15, CANARY_BK, "NCCT BBK")

// ==========================================================================
// NCT (Normal Color Triple): same vertex/matrix inputs as NCCT but no
// per-vertex color tint (no RGBC stage). 30 cycles, 3 sub-passes.
// ==========================================================================
MAKE_DATA_TEST(nct_vxy0, scene_setup, OP_NCT_SF1_LM1, 0, CANARY_VXY,  "NCT VXY0")
MAKE_DATA_TEST(nct_vz0,  scene_setup, OP_NCT_SF1_LM1, 1, CANARY_VZ,   "NCT VZ0")
MAKE_DATA_TEST(nct_vxy1, scene_setup, OP_NCT_SF1_LM1, 2, CANARY_VXY,  "NCT VXY1")
MAKE_DATA_TEST(nct_vz1,  scene_setup, OP_NCT_SF1_LM1, 3, CANARY_VZ,   "NCT VZ1")
MAKE_DATA_TEST(nct_vxy2, scene_setup, OP_NCT_SF1_LM1, 4, CANARY_VXY,  "NCT VXY2")
MAKE_DATA_TEST(nct_vz2,  scene_setup, OP_NCT_SF1_LM1, 5, CANARY_VZ,   "NCT VZ2")
MAKE_CTRL_TEST(nct_l11l12, scene_setup, OP_NCT_SF1_LM1,  8, CANARY_LMAT, "NCT L11L12")
MAKE_CTRL_TEST(nct_l13l21, scene_setup, OP_NCT_SF1_LM1,  9, CANARY_LMAT, "NCT L13L21")
MAKE_CTRL_TEST(nct_l22l23, scene_setup, OP_NCT_SF1_LM1, 10, CANARY_LMAT, "NCT L22L23")
MAKE_CTRL_TEST(nct_l31l32, scene_setup, OP_NCT_SF1_LM1, 11, CANARY_LMAT, "NCT L31L32")
MAKE_CTRL_TEST(nct_l33,    scene_setup, OP_NCT_SF1_LM1, 12, CANARY_LMAT, "NCT L33")
MAKE_CTRL_TEST(nct_lr1lr2, scene_setup, OP_NCT_SF1_LM1, 16, CANARY_LMAT, "NCT LR1LR2")
MAKE_CTRL_TEST(nct_lr3lg1, scene_setup, OP_NCT_SF1_LM1, 17, CANARY_LMAT, "NCT LR3LG1")
MAKE_CTRL_TEST(nct_lg2lg3, scene_setup, OP_NCT_SF1_LM1, 18, CANARY_LMAT, "NCT LG2LG3")
MAKE_CTRL_TEST(nct_lb1lb2, scene_setup, OP_NCT_SF1_LM1, 19, CANARY_LMAT, "NCT LB1LB2")
MAKE_CTRL_TEST(nct_lb3,    scene_setup, OP_NCT_SF1_LM1, 20, CANARY_LMAT, "NCT LB3")
MAKE_CTRL_TEST(nct_rbk, scene_setup, OP_NCT_SF1_LM1, 13, CANARY_BK, "NCT RBK")
MAKE_CTRL_TEST(nct_gbk, scene_setup, OP_NCT_SF1_LM1, 14, CANARY_BK, "NCT GBK")
MAKE_CTRL_TEST(nct_bbk, scene_setup, OP_NCT_SF1_LM1, 15, CANARY_BK, "NCT BBK")

// ==========================================================================
// NCDT (Normal Color Depth-cue Triple): adds a depth-cue stage on top of
// the NCC pipeline, blending the lit color toward FC by IR0. 44 cycles.
//
// Scene tweaks via scene_setup_ncdt(): set IR0 to 0x800 (mid blend, 0.5
// in 1.12), set FC to a non-zero value so depth-cue output differs from
// the lit color path. RGBC stays the same.
// ==========================================================================

MAKE_DATA_TEST(ncdt_vxy0, scene_setup_ncdt, OP_NCDT_SF1_LM1, 0, CANARY_VXY,  "NCDT VXY0")
MAKE_DATA_TEST(ncdt_vz0,  scene_setup_ncdt, OP_NCDT_SF1_LM1, 1, CANARY_VZ,   "NCDT VZ0")
MAKE_DATA_TEST(ncdt_vxy1, scene_setup_ncdt, OP_NCDT_SF1_LM1, 2, CANARY_VXY,  "NCDT VXY1")
MAKE_DATA_TEST(ncdt_vz1,  scene_setup_ncdt, OP_NCDT_SF1_LM1, 3, CANARY_VZ,   "NCDT VZ1")
MAKE_DATA_TEST(ncdt_vxy2, scene_setup_ncdt, OP_NCDT_SF1_LM1, 4, CANARY_VXY,  "NCDT VXY2")
MAKE_DATA_TEST(ncdt_vz2,  scene_setup_ncdt, OP_NCDT_SF1_LM1, 5, CANARY_VZ,   "NCDT VZ2")
MAKE_DATA_TEST(ncdt_rgbc, scene_setup_ncdt, OP_NCDT_SF1_LM1, 6, CANARY_RGBC, "NCDT RGBC")
MAKE_CTRL_TEST(ncdt_l11l12, scene_setup_ncdt, OP_NCDT_SF1_LM1,  8, CANARY_LMAT, "NCDT L11L12")
MAKE_CTRL_TEST(ncdt_l13l21, scene_setup_ncdt, OP_NCDT_SF1_LM1,  9, CANARY_LMAT, "NCDT L13L21")
MAKE_CTRL_TEST(ncdt_l22l23, scene_setup_ncdt, OP_NCDT_SF1_LM1, 10, CANARY_LMAT, "NCDT L22L23")
MAKE_CTRL_TEST(ncdt_l31l32, scene_setup_ncdt, OP_NCDT_SF1_LM1, 11, CANARY_LMAT, "NCDT L31L32")
MAKE_CTRL_TEST(ncdt_l33,    scene_setup_ncdt, OP_NCDT_SF1_LM1, 12, CANARY_LMAT, "NCDT L33")
MAKE_CTRL_TEST(ncdt_lr1lr2, scene_setup_ncdt, OP_NCDT_SF1_LM1, 16, CANARY_LMAT, "NCDT LR1LR2")
MAKE_CTRL_TEST(ncdt_lr3lg1, scene_setup_ncdt, OP_NCDT_SF1_LM1, 17, CANARY_LMAT, "NCDT LR3LG1")
MAKE_CTRL_TEST(ncdt_lg2lg3, scene_setup_ncdt, OP_NCDT_SF1_LM1, 18, CANARY_LMAT, "NCDT LG2LG3")
MAKE_CTRL_TEST(ncdt_lb1lb2, scene_setup_ncdt, OP_NCDT_SF1_LM1, 19, CANARY_LMAT, "NCDT LB1LB2")
MAKE_CTRL_TEST(ncdt_lb3,    scene_setup_ncdt, OP_NCDT_SF1_LM1, 20, CANARY_LMAT, "NCDT LB3")
MAKE_CTRL_TEST(ncdt_rbk, scene_setup_ncdt, OP_NCDT_SF1_LM1, 13, CANARY_BK, "NCDT RBK")
MAKE_CTRL_TEST(ncdt_gbk, scene_setup_ncdt, OP_NCDT_SF1_LM1, 14, CANARY_BK, "NCDT GBK")
MAKE_CTRL_TEST(ncdt_bbk, scene_setup_ncdt, OP_NCDT_SF1_LM1, 15, CANARY_BK, "NCDT BBK")
MAKE_CTRL_TEST(ncdt_rfc, scene_setup_ncdt, OP_NCDT_SF1_LM1, 21, CANARY_FC, "NCDT RFC")
MAKE_CTRL_TEST(ncdt_gfc, scene_setup_ncdt, OP_NCDT_SF1_LM1, 22, CANARY_FC, "NCDT GFC")
MAKE_CTRL_TEST(ncdt_bfc, scene_setup_ncdt, OP_NCDT_SF1_LM1, 23, CANARY_FC, "NCDT BFC")
