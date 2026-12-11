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

// Generated from tests/gte/latency/gte-latency.c: same scenes, canaries and cells.

#include "gwu.h"

// clang-format off

#include "scene-lighting.h"

#define CELLS(X) \
    X(D, ncct_vxy0, scene_setup, OP_NCCT_SF1_LM1, 0, CANARY_VXY, "NCCT VXY0", "XXNN") \
    X(D, ncct_vz0, scene_setup, OP_NCCT_SF1_LM1, 1, CANARY_VZ, "NCCT VZ0", "NNNN") \
    X(D, ncct_vxy1, scene_setup, OP_NCCT_SF1_LM1, 2, CANARY_VXY, "NCCT VXY1", "NNNN") \
    X(D, ncct_vz1, scene_setup, OP_NCCT_SF1_LM1, 3, CANARY_VZ, "NCCT VZ1", "NNNN") \
    X(D, ncct_vxy2, scene_setup, OP_NCCT_SF1_LM1, 4, CANARY_VXY, "NCCT VXY2", "NNNN") \
    X(D, ncct_vz2, scene_setup, OP_NCCT_SF1_LM1, 5, CANARY_VZ, "NCCT VZ2", "NNNN") \
    X(D, ncct_rgbc, scene_setup, OP_NCCT_SF1_LM1, 6, CANARY_RGBC, "NCCT RGBC", "NNNN") \
    X(C, ncct_l11l12, scene_setup, OP_NCCT_SF1_LM1, 8, CANARY_LMAT, "NCCT L11L12", "NNNN") \
    X(C, ncct_l13l21, scene_setup, OP_NCCT_SF1_LM1, 9, CANARY_LMAT, "NCCT L13L21", "NNNN") \
    X(C, ncct_l22l23, scene_setup, OP_NCCT_SF1_LM1, 10, CANARY_LMAT, "NCCT L22L23", "NNNN") \
    X(C, ncct_l31l32, scene_setup, OP_NCCT_SF1_LM1, 11, CANARY_LMAT, "NCCT L31L32", "NNNN") \
    X(C, ncct_l33, scene_setup, OP_NCCT_SF1_LM1, 12, CANARY_LMAT, "NCCT L33", "NNNN") \
    X(C, ncct_lr1lr2, scene_setup, OP_NCCT_SF1_LM1, 16, CANARY_LMAT, "NCCT LR1LR2", "NNNN") \
    X(C, ncct_lr3lg1, scene_setup, OP_NCCT_SF1_LM1, 17, CANARY_LMAT, "NCCT LR3LG1", "NNNN") \
    X(C, ncct_lg2lg3, scene_setup, OP_NCCT_SF1_LM1, 18, CANARY_LMAT, "NCCT LG2LG3", "NNNN") \
    X(C, ncct_lb1lb2, scene_setup, OP_NCCT_SF1_LM1, 19, CANARY_LMAT, "NCCT LB1LB2", "NNNN") \
    X(C, ncct_lb3, scene_setup, OP_NCCT_SF1_LM1, 20, CANARY_LMAT, "NCCT LB3", "NNNN") \
    X(C, ncct_rbk, scene_setup, OP_NCCT_SF1_LM1, 13, CANARY_BK, "NCCT RBK", "NNNN") \
    X(C, ncct_gbk, scene_setup, OP_NCCT_SF1_LM1, 14, CANARY_BK, "NCCT GBK", "NNNN") \
    X(C, ncct_bbk, scene_setup, OP_NCCT_SF1_LM1, 15, CANARY_BK, "NCCT BBK", "NNNN") \
    X(D, nct_vxy0, scene_setup, OP_NCT_SF1_LM1, 0, CANARY_VXY, "NCT VXY0", "XXNN") \
    X(D, nct_vz0, scene_setup, OP_NCT_SF1_LM1, 1, CANARY_VZ, "NCT VZ0", "NNNN") \
    X(D, nct_vxy1, scene_setup, OP_NCT_SF1_LM1, 2, CANARY_VXY, "NCT VXY1", "NNNN") \
    X(D, nct_vz1, scene_setup, OP_NCT_SF1_LM1, 3, CANARY_VZ, "NCT VZ1", "NNNN") \
    X(D, nct_vxy2, scene_setup, OP_NCT_SF1_LM1, 4, CANARY_VXY, "NCT VXY2", "NNNN") \
    X(D, nct_vz2, scene_setup, OP_NCT_SF1_LM1, 5, CANARY_VZ, "NCT VZ2", "NNNN") \
    X(C, nct_l11l12, scene_setup, OP_NCT_SF1_LM1, 8, CANARY_LMAT, "NCT L11L12", "NNNN") \
    X(C, nct_l13l21, scene_setup, OP_NCT_SF1_LM1, 9, CANARY_LMAT, "NCT L13L21", "NNNN") \
    X(C, nct_l22l23, scene_setup, OP_NCT_SF1_LM1, 10, CANARY_LMAT, "NCT L22L23", "NNNN") \
    X(C, nct_l31l32, scene_setup, OP_NCT_SF1_LM1, 11, CANARY_LMAT, "NCT L31L32", "NNNN") \
    X(C, nct_l33, scene_setup, OP_NCT_SF1_LM1, 12, CANARY_LMAT, "NCT L33", "NNNN") \
    X(C, nct_lr1lr2, scene_setup, OP_NCT_SF1_LM1, 16, CANARY_LMAT, "NCT LR1LR2", "NNNN") \
    X(C, nct_lr3lg1, scene_setup, OP_NCT_SF1_LM1, 17, CANARY_LMAT, "NCT LR3LG1", "NNNN") \
    X(C, nct_lg2lg3, scene_setup, OP_NCT_SF1_LM1, 18, CANARY_LMAT, "NCT LG2LG3", "NNNN") \
    X(C, nct_lb1lb2, scene_setup, OP_NCT_SF1_LM1, 19, CANARY_LMAT, "NCT LB1LB2", "NNNN") \
    X(C, nct_lb3, scene_setup, OP_NCT_SF1_LM1, 20, CANARY_LMAT, "NCT LB3", "NNNN") \
    X(C, nct_rbk, scene_setup, OP_NCT_SF1_LM1, 13, CANARY_BK, "NCT RBK", "NNNN") \
    X(C, nct_gbk, scene_setup, OP_NCT_SF1_LM1, 14, CANARY_BK, "NCT GBK", "NNNN") \
    X(C, nct_bbk, scene_setup, OP_NCT_SF1_LM1, 15, CANARY_BK, "NCT BBK", "NNNN") \
    X(D, ncdt_vxy0, scene_setup_ncdt, OP_NCDT_SF1_LM1, 0, CANARY_VXY, "NCDT VXY0", "XXNN") \
    X(D, ncdt_vz0, scene_setup_ncdt, OP_NCDT_SF1_LM1, 1, CANARY_VZ, "NCDT VZ0", "NNNN") \
    X(D, ncdt_vxy1, scene_setup_ncdt, OP_NCDT_SF1_LM1, 2, CANARY_VXY, "NCDT VXY1", "NNNN") \
    X(D, ncdt_vz1, scene_setup_ncdt, OP_NCDT_SF1_LM1, 3, CANARY_VZ, "NCDT VZ1", "NNNN") \
    X(D, ncdt_vxy2, scene_setup_ncdt, OP_NCDT_SF1_LM1, 4, CANARY_VXY, "NCDT VXY2", "NNNN") \
    X(D, ncdt_vz2, scene_setup_ncdt, OP_NCDT_SF1_LM1, 5, CANARY_VZ, "NCDT VZ2", "NNNN") \
    X(D, ncdt_rgbc, scene_setup_ncdt, OP_NCDT_SF1_LM1, 6, CANARY_RGBC, "NCDT RGBC", "NNNN") \
    X(C, ncdt_l11l12, scene_setup_ncdt, OP_NCDT_SF1_LM1, 8, CANARY_LMAT, "NCDT L11L12", "NNNN") \
    X(C, ncdt_l13l21, scene_setup_ncdt, OP_NCDT_SF1_LM1, 9, CANARY_LMAT, "NCDT L13L21", "NNNN") \
    X(C, ncdt_l22l23, scene_setup_ncdt, OP_NCDT_SF1_LM1, 10, CANARY_LMAT, "NCDT L22L23", "NNNN") \
    X(C, ncdt_l31l32, scene_setup_ncdt, OP_NCDT_SF1_LM1, 11, CANARY_LMAT, "NCDT L31L32", "NNNN") \
    X(C, ncdt_l33, scene_setup_ncdt, OP_NCDT_SF1_LM1, 12, CANARY_LMAT, "NCDT L33", "NNNN") \
    X(C, ncdt_lr1lr2, scene_setup_ncdt, OP_NCDT_SF1_LM1, 16, CANARY_LMAT, "NCDT LR1LR2", "NNNN") \
    X(C, ncdt_lr3lg1, scene_setup_ncdt, OP_NCDT_SF1_LM1, 17, CANARY_LMAT, "NCDT LR3LG1", "NNNN") \
    X(C, ncdt_lg2lg3, scene_setup_ncdt, OP_NCDT_SF1_LM1, 18, CANARY_LMAT, "NCDT LG2LG3", "NNNN") \
    X(C, ncdt_lb1lb2, scene_setup_ncdt, OP_NCDT_SF1_LM1, 19, CANARY_LMAT, "NCDT LB1LB2", "NNNN") \
    X(C, ncdt_lb3, scene_setup_ncdt, OP_NCDT_SF1_LM1, 20, CANARY_LMAT, "NCDT LB3", "NNNN") \
    X(C, ncdt_rbk, scene_setup_ncdt, OP_NCDT_SF1_LM1, 13, CANARY_BK, "NCDT RBK", "NNNN") \
    X(C, ncdt_gbk, scene_setup_ncdt, OP_NCDT_SF1_LM1, 14, CANARY_BK, "NCDT GBK", "NNNN") \
    X(C, ncdt_bbk, scene_setup_ncdt, OP_NCDT_SF1_LM1, 15, CANARY_BK, "NCDT BBK", "NNNN") \
    X(C, ncdt_rfc, scene_setup_ncdt, OP_NCDT_SF1_LM1, 21, CANARY_FC, "NCDT RFC", "NNNN") \
    X(C, ncdt_gfc, scene_setup_ncdt, OP_NCDT_SF1_LM1, 22, CANARY_FC, "NCDT GFC", "NNNN") \
    X(C, ncdt_bfc, scene_setup_ncdt, OP_NCDT_SF1_LM1, 23, CANARY_FC, "NCDT BFC", "NNNN") \

CELLS(GWU_FUNCS)

const GwuCell gwu_cells_lighting[] = {CELLS(GWU_ENTRY)};
const int gwu_count_lighting = sizeof(gwu_cells_lighting) / sizeof(gwu_cells_lighting[0]);
