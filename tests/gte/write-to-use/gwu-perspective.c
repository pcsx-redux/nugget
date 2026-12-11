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

// Generated from tests/gte/latency-perspective/gte-latency-perspective.c: same scenes, canaries and cells.

#include "gwu.h"

// clang-format off

#include "scene-perspective.h"

#define CELLS(X) \
    X(D, rtps_vxy0, scene_setup, OP_RTPS_SF1_LM1, 0, CANARY_VXY, "RTPS VXY0", "NNNN") \
    X(D, rtps_vz0, scene_setup, OP_RTPS_SF1_LM1, 1, CANARY_VZ, "RTPS VZ0", "NNNN") \
    X(C, rtps_r11r12, scene_setup, OP_RTPS_SF1_LM1, 0, CANARY_RMAT, "RTPS R11R12", "NNNN") \
    X(C, rtps_r13r21, scene_setup, OP_RTPS_SF1_LM1, 1, CANARY_RMAT, "RTPS R13R21", "NNNN") \
    X(C, rtps_r22r23, scene_setup, OP_RTPS_SF1_LM1, 2, CANARY_RMAT, "RTPS R22R23", "NNNN") \
    X(C, rtps_r31r32, scene_setup, OP_RTPS_SF1_LM1, 3, CANARY_RMAT, "RTPS R31R32", "OXNN") \
    X(C, rtps_r33, scene_setup, OP_RTPS_SF1_LM1, 4, CANARY_RMAT, "RTPS R33", "NNNN") \
    X(C, rtps_trx, scene_setup, OP_RTPS_SF1_LM1, 5, CANARY_TR, "RTPS TRX", "NNNN") \
    X(C, rtps_try, scene_setup, OP_RTPS_SF1_LM1, 6, CANARY_TR, "RTPS TRY", "NNNN") \
    X(C, rtps_trz, scene_setup, OP_RTPS_SF1_LM1, 7, CANARY_TR, "RTPS TRZ", "OONN") \
    X(C, rtps_ofx, scene_setup, OP_RTPS_SF1_LM1, 24, CANARY_OF, "RTPS OFX", "NNNN") \
    X(C, rtps_ofy, scene_setup, OP_RTPS_SF1_LM1, 25, CANARY_OF, "RTPS OFY", "NNNN") \
    X(C, rtps_h, scene_setup, OP_RTPS_SF1_LM1, 26, CANARY_H, "RTPS H", "NNNN") \
    X(C, rtps_dqa, scene_setup, OP_RTPS_SF1_LM1, 27, CANARY_DQA, "RTPS DQA", "NNNN") \
    X(C, rtps_dqb, scene_setup, OP_RTPS_SF1_LM1, 28, CANARY_DQB, "RTPS DQB", "NNNN") \
    X(D, rtpt_vxy0, scene_setup, OP_RTPT_SF1_LM1, 0, CANARY_VXY, "RTPT VXY0", "XNNN") \
    X(D, rtpt_vz0, scene_setup, OP_RTPT_SF1_LM1, 1, CANARY_VZ, "RTPT VZ0", "NNNN") \
    X(D, rtpt_vxy1, scene_setup, OP_RTPT_SF1_LM1, 2, CANARY_VXY, "RTPT VXY1", "NNNN") \
    X(D, rtpt_vz1, scene_setup, OP_RTPT_SF1_LM1, 3, CANARY_VZ, "RTPT VZ1", "NNNN") \
    X(D, rtpt_vxy2, scene_setup, OP_RTPT_SF1_LM1, 4, CANARY_VXY, "RTPT VXY2", "NNNN") \
    X(D, rtpt_vz2, scene_setup, OP_RTPT_SF1_LM1, 5, CANARY_VZ, "RTPT VZ2", "NNNN") \
    X(C, rtpt_r11r12, scene_setup, OP_RTPT_SF1_LM1, 0, CANARY_RMAT, "RTPT R11R12", "XNNN") \
    X(C, rtpt_r13r21, scene_setup, OP_RTPT_SF1_LM1, 1, CANARY_RMAT, "RTPT R13R21", "NNNN") \
    X(C, rtpt_r22r23, scene_setup, OP_RTPT_SF1_LM1, 2, CANARY_RMAT, "RTPT R22R23", "NNNN") \
    X(C, rtpt_r31r32, scene_setup, OP_RTPT_SF1_LM1, 3, CANARY_RMAT, "RTPT R31R32", "X?NN") \
    X(C, rtpt_r33, scene_setup, OP_RTPT_SF1_LM1, 4, CANARY_RMAT, "RTPT R33", "NNNN") \
    X(C, rtpt_trx, scene_setup, OP_RTPT_SF1_LM1, 5, CANARY_TR, "RTPT TRX", "XNNN") \
    X(C, rtpt_try, scene_setup, OP_RTPT_SF1_LM1, 6, CANARY_TR, "RTPT TRY", "NNNN") \
    X(C, rtpt_trz, scene_setup, OP_RTPT_SF1_LM1, 7, CANARY_TR, "RTPT TRZ", "X?NN") \
    X(C, rtpt_ofx, scene_setup, OP_RTPT_SF1_LM1, 24, CANARY_OF, "RTPT OFX", "NNNN") \
    X(C, rtpt_ofy, scene_setup, OP_RTPT_SF1_LM1, 25, CANARY_OF, "RTPT OFY", "NNNN") \
    X(C, rtpt_h, scene_setup, OP_RTPT_SF1_LM1, 26, CANARY_H, "RTPT H", "NNNN") \
    X(C, rtpt_dqa, scene_setup, OP_RTPT_SF1_LM1, 27, CANARY_DQA, "RTPT DQA", "NNNN") \
    X(C, rtpt_dqb, scene_setup, OP_RTPT_SF1_LM1, 28, CANARY_DQB, "RTPT DQB", "NNNN") \

CELLS(GWU_FUNCS)

const GwuCell gwu_cells_perspective[] = {CELLS(GWU_ENTRY)};
const int gwu_count_perspective = sizeof(gwu_cells_perspective) / sizeof(gwu_cells_perspective[0]);
