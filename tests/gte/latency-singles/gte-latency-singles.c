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

// GTE input-register latency probe - lighting singles family.
// Single-vertex variants of the lighting pipeline: NCS, NCCS, NCDS.
// Each operates only on V0 (no V1/V2), but goes through the full
// lighting -> color/depth-cue stages.

#include "gte-latency-common.h"

// clang-format off

#include "scene-singles.h"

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
// NCS (Normal Color Single): lighting only, no per-vertex color tint.
// 14 cycles. Reads V0, LLM, LCM, BK.
// ==========================================================================
MAKE_DATA_TEST(ncs_vxy0, scene_setup, OP_NCS_SF1_LM1, 0, CANARY_VXY,  "NCS VXY0")
MAKE_DATA_TEST(ncs_vz0,  scene_setup, OP_NCS_SF1_LM1, 1, CANARY_VZ,   "NCS VZ0")
MAKE_CTRL_TEST(ncs_l11l12, scene_setup, OP_NCS_SF1_LM1,  8, CANARY_LMAT, "NCS L11L12")
MAKE_CTRL_TEST(ncs_l13l21, scene_setup, OP_NCS_SF1_LM1,  9, CANARY_LMAT, "NCS L13L21")
MAKE_CTRL_TEST(ncs_l22l23, scene_setup, OP_NCS_SF1_LM1, 10, CANARY_LMAT, "NCS L22L23")
MAKE_CTRL_TEST(ncs_l31l32, scene_setup, OP_NCS_SF1_LM1, 11, CANARY_LMAT, "NCS L31L32")
MAKE_CTRL_TEST(ncs_l33,    scene_setup, OP_NCS_SF1_LM1, 12, CANARY_LMAT, "NCS L33")
MAKE_CTRL_TEST(ncs_lr1lr2, scene_setup, OP_NCS_SF1_LM1, 16, CANARY_LMAT, "NCS LR1LR2")
MAKE_CTRL_TEST(ncs_lr3lg1, scene_setup, OP_NCS_SF1_LM1, 17, CANARY_LMAT, "NCS LR3LG1")
MAKE_CTRL_TEST(ncs_lg2lg3, scene_setup, OP_NCS_SF1_LM1, 18, CANARY_LMAT, "NCS LG2LG3")
MAKE_CTRL_TEST(ncs_lb1lb2, scene_setup, OP_NCS_SF1_LM1, 19, CANARY_LMAT, "NCS LB1LB2")
MAKE_CTRL_TEST(ncs_lb3,    scene_setup, OP_NCS_SF1_LM1, 20, CANARY_LMAT, "NCS LB3")
MAKE_CTRL_TEST(ncs_rbk, scene_setup, OP_NCS_SF1_LM1, 13, CANARY_BK, "NCS RBK")
MAKE_CTRL_TEST(ncs_gbk, scene_setup, OP_NCS_SF1_LM1, 14, CANARY_BK, "NCS GBK")
MAKE_CTRL_TEST(ncs_bbk, scene_setup, OP_NCS_SF1_LM1, 15, CANARY_BK, "NCS BBK")

// ==========================================================================
// NCCS (Normal Color Color Single): lighting + per-vertex RGBC tint.
// 17 cycles. Adds RGBC to NCS's input set.
// ==========================================================================
MAKE_DATA_TEST(nccs_vxy0, scene_setup, OP_NCCS_SF1_LM1, 0, CANARY_VXY,  "NCCS VXY0")
MAKE_DATA_TEST(nccs_vz0,  scene_setup, OP_NCCS_SF1_LM1, 1, CANARY_VZ,   "NCCS VZ0")
MAKE_DATA_TEST(nccs_rgbc, scene_setup, OP_NCCS_SF1_LM1, 6, CANARY_RGBC, "NCCS RGBC")
MAKE_CTRL_TEST(nccs_l11l12, scene_setup, OP_NCCS_SF1_LM1,  8, CANARY_LMAT, "NCCS L11L12")
MAKE_CTRL_TEST(nccs_l13l21, scene_setup, OP_NCCS_SF1_LM1,  9, CANARY_LMAT, "NCCS L13L21")
MAKE_CTRL_TEST(nccs_l22l23, scene_setup, OP_NCCS_SF1_LM1, 10, CANARY_LMAT, "NCCS L22L23")
MAKE_CTRL_TEST(nccs_l31l32, scene_setup, OP_NCCS_SF1_LM1, 11, CANARY_LMAT, "NCCS L31L32")
MAKE_CTRL_TEST(nccs_l33,    scene_setup, OP_NCCS_SF1_LM1, 12, CANARY_LMAT, "NCCS L33")
MAKE_CTRL_TEST(nccs_lr1lr2, scene_setup, OP_NCCS_SF1_LM1, 16, CANARY_LMAT, "NCCS LR1LR2")
MAKE_CTRL_TEST(nccs_lr3lg1, scene_setup, OP_NCCS_SF1_LM1, 17, CANARY_LMAT, "NCCS LR3LG1")
MAKE_CTRL_TEST(nccs_lg2lg3, scene_setup, OP_NCCS_SF1_LM1, 18, CANARY_LMAT, "NCCS LG2LG3")
MAKE_CTRL_TEST(nccs_lb1lb2, scene_setup, OP_NCCS_SF1_LM1, 19, CANARY_LMAT, "NCCS LB1LB2")
MAKE_CTRL_TEST(nccs_lb3,    scene_setup, OP_NCCS_SF1_LM1, 20, CANARY_LMAT, "NCCS LB3")
MAKE_CTRL_TEST(nccs_rbk, scene_setup, OP_NCCS_SF1_LM1, 13, CANARY_BK, "NCCS RBK")
MAKE_CTRL_TEST(nccs_gbk, scene_setup, OP_NCCS_SF1_LM1, 14, CANARY_BK, "NCCS GBK")
MAKE_CTRL_TEST(nccs_bbk, scene_setup, OP_NCCS_SF1_LM1, 15, CANARY_BK, "NCCS BBK")

// ==========================================================================
// NCDS (Normal Color Depth-cue Single): lighting + RGBC + depth cue.
// 19 cycles. Adds FC to NCCS's input set.
// ==========================================================================
MAKE_DATA_TEST(ncds_vxy0, scene_setup, OP_NCDS_SF1_LM1, 0, CANARY_VXY,  "NCDS VXY0")
MAKE_DATA_TEST(ncds_vz0,  scene_setup, OP_NCDS_SF1_LM1, 1, CANARY_VZ,   "NCDS VZ0")
MAKE_DATA_TEST(ncds_rgbc, scene_setup, OP_NCDS_SF1_LM1, 6, CANARY_RGBC, "NCDS RGBC")
MAKE_CTRL_TEST(ncds_l11l12, scene_setup, OP_NCDS_SF1_LM1,  8, CANARY_LMAT, "NCDS L11L12")
MAKE_CTRL_TEST(ncds_l13l21, scene_setup, OP_NCDS_SF1_LM1,  9, CANARY_LMAT, "NCDS L13L21")
MAKE_CTRL_TEST(ncds_l22l23, scene_setup, OP_NCDS_SF1_LM1, 10, CANARY_LMAT, "NCDS L22L23")
MAKE_CTRL_TEST(ncds_l31l32, scene_setup, OP_NCDS_SF1_LM1, 11, CANARY_LMAT, "NCDS L31L32")
MAKE_CTRL_TEST(ncds_l33,    scene_setup, OP_NCDS_SF1_LM1, 12, CANARY_LMAT, "NCDS L33")
MAKE_CTRL_TEST(ncds_lr1lr2, scene_setup, OP_NCDS_SF1_LM1, 16, CANARY_LMAT, "NCDS LR1LR2")
MAKE_CTRL_TEST(ncds_lr3lg1, scene_setup, OP_NCDS_SF1_LM1, 17, CANARY_LMAT, "NCDS LR3LG1")
MAKE_CTRL_TEST(ncds_lg2lg3, scene_setup, OP_NCDS_SF1_LM1, 18, CANARY_LMAT, "NCDS LG2LG3")
MAKE_CTRL_TEST(ncds_lb1lb2, scene_setup, OP_NCDS_SF1_LM1, 19, CANARY_LMAT, "NCDS LB1LB2")
MAKE_CTRL_TEST(ncds_lb3,    scene_setup, OP_NCDS_SF1_LM1, 20, CANARY_LMAT, "NCDS LB3")
MAKE_CTRL_TEST(ncds_rbk, scene_setup, OP_NCDS_SF1_LM1, 13, CANARY_BK, "NCDS RBK")
MAKE_CTRL_TEST(ncds_gbk, scene_setup, OP_NCDS_SF1_LM1, 14, CANARY_BK, "NCDS GBK")
MAKE_CTRL_TEST(ncds_bbk, scene_setup, OP_NCDS_SF1_LM1, 15, CANARY_BK, "NCDS BBK")
MAKE_CTRL_TEST(ncds_rfc, scene_setup, OP_NCDS_SF1_LM1, 21, CANARY_FC, "NCDS RFC")
MAKE_CTRL_TEST(ncds_gfc, scene_setup, OP_NCDS_SF1_LM1, 22, CANARY_FC, "NCDS GFC")
MAKE_CTRL_TEST(ncds_bfc, scene_setup, OP_NCDS_SF1_LM1, 23, CANARY_FC, "NCDS BFC")
