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

// GTE input-register latency probe - math family.
// Covers SQR (5 cycles), OP (6 cycles), NCLIP (8 cycles).

#include "gte-latency-common.h"

// clang-format off

#include "scene-math.h"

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
// SQR (Square): IR1/2/3 squared. 5 cycles.
// ==========================================================================
MAKE_DATA_TEST(sqr_ir1, scene_setup, OP_SQR_SF1_LM1,  9, CANARY_IR, "SQR IR1")
MAKE_DATA_TEST(sqr_ir2, scene_setup, OP_SQR_SF1_LM1, 10, CANARY_IR, "SQR IR2")
MAKE_DATA_TEST(sqr_ir3, scene_setup, OP_SQR_SF1_LM1, 11, CANARY_IR, "SQR IR3")

// ==========================================================================
// OP (cross product of R diagonal and IR): 6 cycles.
// Reads R11, R22, R33 (low halves of R11R12, R22R23, and R33) and IR1/2/3.
// ==========================================================================
MAKE_DATA_TEST(op_ir1, scene_setup, OP_OP_SF1_LM1,  9, CANARY_IR, "OP IR1")
MAKE_DATA_TEST(op_ir2, scene_setup, OP_OP_SF1_LM1, 10, CANARY_IR, "OP IR2")
MAKE_DATA_TEST(op_ir3, scene_setup, OP_OP_SF1_LM1, 11, CANARY_IR, "OP IR3")
MAKE_CTRL_TEST(op_r11r12, scene_setup, OP_OP_SF1_LM1, 0, CANARY_RMAT, "OP R11R12")
MAKE_CTRL_TEST(op_r22r23, scene_setup, OP_OP_SF1_LM1, 2, CANARY_RMAT, "OP R22R23")
MAKE_CTRL_TEST(op_r33,    scene_setup, OP_OP_SF1_LM1, 4, CANARY_RMAT, "OP R33")

// ==========================================================================
// NCLIP (normal clip - signed area of screen-space triangle): 8 cycles.
// Reads SXY0, SXY1, SXY2 (data regs 12, 13, 14).
// ==========================================================================
MAKE_DATA_TEST(nclip_sxy0, scene_setup, OP_NCLIP, 12, CANARY_SXY, "NCLIP SXY0")
MAKE_DATA_TEST(nclip_sxy1, scene_setup, OP_NCLIP, 13, CANARY_SXY, "NCLIP SXY1")
MAKE_DATA_TEST(nclip_sxy2, scene_setup, OP_NCLIP, 14, CANARY_SXY, "NCLIP SXY2")
