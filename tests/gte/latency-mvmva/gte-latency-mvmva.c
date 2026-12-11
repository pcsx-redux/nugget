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

// GTE input-register latency probe - MVMVA family.
// MVMVA is the parameterized matrix-vector-multiply-add. 8 cycles regardless
// of parameter selection. We probe three documented variants:
//   - (mx=RT, v=V0, cv=TR): rotation transform   (used inside RTPS)
//   - (mx=LL, v=V0, cv=BK): light                (used inside lighting)
//   - (mx=LC, v=IR, cv=BK): color matrix         (used inside lighting)

#include "gte-latency-common.h"

// clang-format off

#include "scene-mvmva.h"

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
// MVMVA(RT, V0, TR): rotation transform. 8 cycles.
// Reads R-matrix, V0, TR.
// ==========================================================================
MAKE_DATA_TEST(mvmva_rt_v0_tr_vxy0, scene_setup, OP_MVMVA_RT_V0_TR, 0, CANARY_VXY, "MVMVA(RT,V0,TR) VXY0")
MAKE_DATA_TEST(mvmva_rt_v0_tr_vz0,  scene_setup, OP_MVMVA_RT_V0_TR, 1, CANARY_VZ,  "MVMVA(RT,V0,TR) VZ0")
MAKE_CTRL_TEST(mvmva_rt_v0_tr_r11r12, scene_setup, OP_MVMVA_RT_V0_TR, 0, CANARY_MAT, "MVMVA(RT,V0,TR) R11R12")
MAKE_CTRL_TEST(mvmva_rt_v0_tr_r13r21, scene_setup, OP_MVMVA_RT_V0_TR, 1, CANARY_MAT, "MVMVA(RT,V0,TR) R13R21")
MAKE_CTRL_TEST(mvmva_rt_v0_tr_r22r23, scene_setup, OP_MVMVA_RT_V0_TR, 2, CANARY_MAT, "MVMVA(RT,V0,TR) R22R23")
MAKE_CTRL_TEST(mvmva_rt_v0_tr_r31r32, scene_setup, OP_MVMVA_RT_V0_TR, 3, CANARY_MAT, "MVMVA(RT,V0,TR) R31R32")
MAKE_CTRL_TEST(mvmva_rt_v0_tr_r33,    scene_setup, OP_MVMVA_RT_V0_TR, 4, CANARY_MAT, "MVMVA(RT,V0,TR) R33")
MAKE_CTRL_TEST(mvmva_rt_v0_tr_trx, scene_setup, OP_MVMVA_RT_V0_TR, 5, CANARY_TR, "MVMVA(RT,V0,TR) TRX")
MAKE_CTRL_TEST(mvmva_rt_v0_tr_try, scene_setup, OP_MVMVA_RT_V0_TR, 6, CANARY_TR, "MVMVA(RT,V0,TR) TRY")
MAKE_CTRL_TEST(mvmva_rt_v0_tr_trz, scene_setup, OP_MVMVA_RT_V0_TR, 7, CANARY_TR, "MVMVA(RT,V0,TR) TRZ")

// ==========================================================================
// MVMVA(LL, V0, BK): light pass. 8 cycles. Reads L-matrix, V0, BK.
// ==========================================================================
MAKE_DATA_TEST(mvmva_ll_v0_bk_vxy0, scene_setup, OP_MVMVA_LL_V0_BK, 0, CANARY_VXY, "MVMVA(LL,V0,BK) VXY0")
MAKE_DATA_TEST(mvmva_ll_v0_bk_vz0,  scene_setup, OP_MVMVA_LL_V0_BK, 1, CANARY_VZ,  "MVMVA(LL,V0,BK) VZ0")
MAKE_CTRL_TEST(mvmva_ll_v0_bk_l11l12, scene_setup, OP_MVMVA_LL_V0_BK,  8, CANARY_MAT, "MVMVA(LL,V0,BK) L11L12")
MAKE_CTRL_TEST(mvmva_ll_v0_bk_l13l21, scene_setup, OP_MVMVA_LL_V0_BK,  9, CANARY_MAT, "MVMVA(LL,V0,BK) L13L21")
MAKE_CTRL_TEST(mvmva_ll_v0_bk_l22l23, scene_setup, OP_MVMVA_LL_V0_BK, 10, CANARY_MAT, "MVMVA(LL,V0,BK) L22L23")
MAKE_CTRL_TEST(mvmva_ll_v0_bk_l31l32, scene_setup, OP_MVMVA_LL_V0_BK, 11, CANARY_MAT, "MVMVA(LL,V0,BK) L31L32")
MAKE_CTRL_TEST(mvmva_ll_v0_bk_l33,    scene_setup, OP_MVMVA_LL_V0_BK, 12, CANARY_MAT, "MVMVA(LL,V0,BK) L33")
MAKE_CTRL_TEST(mvmva_ll_v0_bk_rbk, scene_setup, OP_MVMVA_LL_V0_BK, 13, CANARY_BK, "MVMVA(LL,V0,BK) RBK")
MAKE_CTRL_TEST(mvmva_ll_v0_bk_gbk, scene_setup, OP_MVMVA_LL_V0_BK, 14, CANARY_BK, "MVMVA(LL,V0,BK) GBK")
MAKE_CTRL_TEST(mvmva_ll_v0_bk_bbk, scene_setup, OP_MVMVA_LL_V0_BK, 15, CANARY_BK, "MVMVA(LL,V0,BK) BBK")

// ==========================================================================
// MVMVA(LC, IR, BK): color matrix pass. 8 cycles. Reads LC-matrix, IR, BK.
// ==========================================================================
MAKE_DATA_TEST(mvmva_lc_ir_bk_ir1, scene_setup, OP_MVMVA_LC_IR_BK,  9, CANARY_IR, "MVMVA(LC,IR,BK) IR1")
MAKE_DATA_TEST(mvmva_lc_ir_bk_ir2, scene_setup, OP_MVMVA_LC_IR_BK, 10, CANARY_IR, "MVMVA(LC,IR,BK) IR2")
MAKE_DATA_TEST(mvmva_lc_ir_bk_ir3, scene_setup, OP_MVMVA_LC_IR_BK, 11, CANARY_IR, "MVMVA(LC,IR,BK) IR3")
MAKE_CTRL_TEST(mvmva_lc_ir_bk_lr1lr2, scene_setup, OP_MVMVA_LC_IR_BK, 16, CANARY_MAT, "MVMVA(LC,IR,BK) LR1LR2")
MAKE_CTRL_TEST(mvmva_lc_ir_bk_lr3lg1, scene_setup, OP_MVMVA_LC_IR_BK, 17, CANARY_MAT, "MVMVA(LC,IR,BK) LR3LG1")
MAKE_CTRL_TEST(mvmva_lc_ir_bk_lg2lg3, scene_setup, OP_MVMVA_LC_IR_BK, 18, CANARY_MAT, "MVMVA(LC,IR,BK) LG2LG3")
MAKE_CTRL_TEST(mvmva_lc_ir_bk_lb1lb2, scene_setup, OP_MVMVA_LC_IR_BK, 19, CANARY_MAT, "MVMVA(LC,IR,BK) LB1LB2")
MAKE_CTRL_TEST(mvmva_lc_ir_bk_lb3,    scene_setup, OP_MVMVA_LC_IR_BK, 20, CANARY_MAT, "MVMVA(LC,IR,BK) LB3")
MAKE_CTRL_TEST(mvmva_lc_ir_bk_rbk, scene_setup, OP_MVMVA_LC_IR_BK, 13, CANARY_BK, "MVMVA(LC,IR,BK) RBK")
MAKE_CTRL_TEST(mvmva_lc_ir_bk_gbk, scene_setup, OP_MVMVA_LC_IR_BK, 14, CANARY_BK, "MVMVA(LC,IR,BK) GBK")
MAKE_CTRL_TEST(mvmva_lc_ir_bk_bbk, scene_setup, OP_MVMVA_LC_IR_BK, 15, CANARY_BK, "MVMVA(LC,IR,BK) BBK")
