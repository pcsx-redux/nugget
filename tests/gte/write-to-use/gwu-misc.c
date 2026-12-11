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

// Generated from tests/gte/latency-misc/gte-latency-misc.c: same scenes, canaries and cells.

#include "gwu.h"

// clang-format off

#include "scene-misc.h"

#define CELLS(X) \
    X(D, avsz3_sz1, scene_setup, OP_AVSZ3, 17, CANARY_SZ, "AVSZ3 SZ1", "OONN") \
    X(D, avsz3_sz2, scene_setup, OP_AVSZ3, 18, CANARY_SZ, "AVSZ3 SZ2", "ONNN") \
    X(D, avsz3_sz3, scene_setup, OP_AVSZ3, 19, CANARY_SZ, "AVSZ3 SZ3", "NNNN") \
    X(C, avsz3_zsf3, scene_setup, OP_AVSZ3, 29, CANARY_ZSF, "AVSZ3 ZSF3", "XXNN") \
    X(D, avsz4_sz0, scene_setup, OP_AVSZ4, 16, CANARY_SZ, "AVSZ4 SZ0", "NNNN") \
    X(D, avsz4_sz1, scene_setup, OP_AVSZ4, 17, CANARY_SZ, "AVSZ4 SZ1", "OONN") \
    X(D, avsz4_sz2, scene_setup, OP_AVSZ4, 18, CANARY_SZ, "AVSZ4 SZ2", "ONNN") \
    X(D, avsz4_sz3, scene_setup, OP_AVSZ4, 19, CANARY_SZ, "AVSZ4 SZ3", "NNNN") \
    X(C, avsz4_zsf4, scene_setup, OP_AVSZ4, 30, CANARY_ZSF, "AVSZ4 ZSF4", "XXNN") \
    X(D, gpf_ir0, scene_setup, OP_GPF_SF1_LM1, 8, CANARY_IR0, "GPF IR0", "XXNN") \
    X(D, gpf_ir1, scene_setup, OP_GPF_SF1_LM1, 9, CANARY_IR, "GPF IR1", "OONN") \
    X(D, gpf_ir2, scene_setup, OP_GPF_SF1_LM1, 10, CANARY_IR, "GPF IR2", "ONNN") \
    X(D, gpf_ir3, scene_setup, OP_GPF_SF1_LM1, 11, CANARY_IR, "GPF IR3", "NNNN") \
    X(D, gpl_ir0, scene_setup, OP_GPL_SF1_LM1, 8, CANARY_IR0, "GPL IR0", "XXNN") \
    X(D, gpl_ir1, scene_setup, OP_GPL_SF1_LM1, 9, CANARY_IR, "GPL IR1", "O?NN") \
    X(D, gpl_ir2, scene_setup, OP_GPL_SF1_LM1, 10, CANARY_IR, "GPL IR2", "ONNN") \
    X(D, gpl_ir3, scene_setup, OP_GPL_SF1_LM1, 11, CANARY_IR, "GPL IR3", "NNNN") \
    X(D, gpl_mac1, scene_setup, OP_GPL_SF1_LM1, 25, CANARY_MAC, "GPL MAC1", "OONN") \
    X(D, gpl_mac2, scene_setup, OP_GPL_SF1_LM1, 26, CANARY_MAC, "GPL MAC2", "ONNN") \
    X(D, gpl_mac3, scene_setup, OP_GPL_SF1_LM1, 27, CANARY_MAC, "GPL MAC3", "NNNN") \

CELLS(GWU_FUNCS)

const GwuCell gwu_cells_misc[] = {CELLS(GWU_ENTRY)};
const int gwu_count_misc = sizeof(gwu_cells_misc) / sizeof(gwu_cells_misc[0]);
