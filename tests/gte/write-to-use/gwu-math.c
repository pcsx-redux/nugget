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

// Generated from tests/gte/latency-math/gte-latency-math.c: same scenes, canaries and cells.

#include "gwu.h"

// clang-format off

#include "scene-math.h"

#define CELLS(X) \
    X(D, sqr_ir1, scene_setup, OP_SQR_SF1_LM1, 9, CANARY_IR, "SQR IR1", "OONN") \
    X(D, sqr_ir2, scene_setup, OP_SQR_SF1_LM1, 10, CANARY_IR, "SQR IR2", "ONNN") \
    X(D, sqr_ir3, scene_setup, OP_SQR_SF1_LM1, 11, CANARY_IR, "SQR IR3", "NNNN") \
    X(D, op_ir1, scene_setup, OP_OP_SF1_LM1, 9, CANARY_IR, "OP IR1", "NNNN") \
    X(D, op_ir2, scene_setup, OP_OP_SF1_LM1, 10, CANARY_IR, "OP IR2", "ONNN") \
    X(D, op_ir3, scene_setup, OP_OP_SF1_LM1, 11, CANARY_IR, "OP IR3", "XXNN") \
    X(C, op_r11r12, scene_setup, OP_OP_SF1_LM1, 0, CANARY_RMAT, "OP R11R12", "XNNN") \
    X(C, op_r22r23, scene_setup, OP_OP_SF1_LM1, 2, CANARY_RMAT, "OP R22R23", "XXNN") \
    X(C, op_r33, scene_setup, OP_OP_SF1_LM1, 4, CANARY_RMAT, "OP R33", "XNNN") \
    X(D, nclip_sxy0, scene_setup, OP_NCLIP, 12, CANARY_SXY, "NCLIP SXY0", "XXNN") \
    X(D, nclip_sxy1, scene_setup, OP_NCLIP, 13, CANARY_SXY, "NCLIP SXY1", "XNNN") \
    X(D, nclip_sxy2, scene_setup, OP_NCLIP, 14, CANARY_SXY, "NCLIP SXY2", "XXNN") \

CELLS(GWU_FUNCS)

const GwuCell gwu_cells_math[] = {CELLS(GWU_ENTRY)};
const int gwu_count_math = sizeof(gwu_cells_math) / sizeof(gwu_cells_math[0]);
