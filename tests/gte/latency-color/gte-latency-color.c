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

// GTE input-register latency probe - color family.
// Covers CC (11 cycles) and CDP (13 cycles).

#include "gte-latency-common.h"

// clang-format off

#include "scene-color.h"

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
// CC (Color Color): tints RGBC by lit color (LCM*IR + BK -> mult by RGB).
// 11 cycles. Reads LCM, BK, IR1/2/3, RGBC.
// ==========================================================================
MAKE_DATA_TEST(cc_rgbc, scene_setup, OP_CC_SF1_LM1,  6, CANARY_RGBC, "CC RGBC")
MAKE_DATA_TEST(cc_ir1,  scene_setup, OP_CC_SF1_LM1,  9, CANARY_IR,   "CC IR1")
MAKE_DATA_TEST(cc_ir2,  scene_setup, OP_CC_SF1_LM1, 10, CANARY_IR,   "CC IR2")
MAKE_DATA_TEST(cc_ir3,  scene_setup, OP_CC_SF1_LM1, 11, CANARY_IR,   "CC IR3")
MAKE_CTRL_TEST(cc_lr1lr2, scene_setup, OP_CC_SF1_LM1, 16, CANARY_LMAT, "CC LR1LR2")
MAKE_CTRL_TEST(cc_lr3lg1, scene_setup, OP_CC_SF1_LM1, 17, CANARY_LMAT, "CC LR3LG1")
MAKE_CTRL_TEST(cc_lg2lg3, scene_setup, OP_CC_SF1_LM1, 18, CANARY_LMAT, "CC LG2LG3")
MAKE_CTRL_TEST(cc_lb1lb2, scene_setup, OP_CC_SF1_LM1, 19, CANARY_LMAT, "CC LB1LB2")
MAKE_CTRL_TEST(cc_lb3,    scene_setup, OP_CC_SF1_LM1, 20, CANARY_LMAT, "CC LB3")
MAKE_CTRL_TEST(cc_rbk, scene_setup, OP_CC_SF1_LM1, 13, CANARY_BK, "CC RBK")
MAKE_CTRL_TEST(cc_gbk, scene_setup, OP_CC_SF1_LM1, 14, CANARY_BK, "CC GBK")
MAKE_CTRL_TEST(cc_bbk, scene_setup, OP_CC_SF1_LM1, 15, CANARY_BK, "CC BBK")

// ==========================================================================
// CDP (Color Depth-cue Pass): CC's color stage + depth-cue toward FC.
// 13 cycles. Reads LCM, BK, IR0/1/2/3, RGBC, FC.
// ==========================================================================
MAKE_DATA_TEST(cdp_rgbc, scene_setup, OP_CDP_SF1_LM1,  6, CANARY_RGBC, "CDP RGBC")
MAKE_DATA_TEST(cdp_ir0,  scene_setup, OP_CDP_SF1_LM1,  8, CANARY_IR0,  "CDP IR0")
MAKE_DATA_TEST(cdp_ir1,  scene_setup, OP_CDP_SF1_LM1,  9, CANARY_IR,   "CDP IR1")
MAKE_DATA_TEST(cdp_ir2,  scene_setup, OP_CDP_SF1_LM1, 10, CANARY_IR,   "CDP IR2")
MAKE_DATA_TEST(cdp_ir3,  scene_setup, OP_CDP_SF1_LM1, 11, CANARY_IR,   "CDP IR3")
MAKE_CTRL_TEST(cdp_lr1lr2, scene_setup, OP_CDP_SF1_LM1, 16, CANARY_LMAT, "CDP LR1LR2")
MAKE_CTRL_TEST(cdp_lr3lg1, scene_setup, OP_CDP_SF1_LM1, 17, CANARY_LMAT, "CDP LR3LG1")
MAKE_CTRL_TEST(cdp_lg2lg3, scene_setup, OP_CDP_SF1_LM1, 18, CANARY_LMAT, "CDP LG2LG3")
MAKE_CTRL_TEST(cdp_lb1lb2, scene_setup, OP_CDP_SF1_LM1, 19, CANARY_LMAT, "CDP LB1LB2")
MAKE_CTRL_TEST(cdp_lb3,    scene_setup, OP_CDP_SF1_LM1, 20, CANARY_LMAT, "CDP LB3")
MAKE_CTRL_TEST(cdp_rbk, scene_setup, OP_CDP_SF1_LM1, 13, CANARY_BK, "CDP RBK")
MAKE_CTRL_TEST(cdp_gbk, scene_setup, OP_CDP_SF1_LM1, 14, CANARY_BK, "CDP GBK")
MAKE_CTRL_TEST(cdp_bbk, scene_setup, OP_CDP_SF1_LM1, 15, CANARY_BK, "CDP BBK")
MAKE_CTRL_TEST(cdp_rfc, scene_setup, OP_CDP_SF1_LM1, 21, CANARY_FC, "CDP RFC")
MAKE_CTRL_TEST(cdp_gfc, scene_setup, OP_CDP_SF1_LM1, 22, CANARY_FC, "CDP GFC")
MAKE_CTRL_TEST(cdp_bfc, scene_setup, OP_CDP_SF1_LM1, 23, CANARY_FC, "CDP BFC")
