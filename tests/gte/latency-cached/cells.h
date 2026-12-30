#pragma once

// The inputs of every command, and N for both halves of each: the lower and the
// upper one, or the color and the CODE byte. Measured on consoles, the same on
// SCPH-1000, SCPH-1001, SCPH-5501 and SCPH-7001.

#define NA (-1)
#define END 0xff
#define INTERNAL 0x80
#define MAXCELLS 32

struct Cell {
    uint8_t reg;
    // Bits 0-2: the vertices whose result (FIFO entry) depends on the register.
    // 0: a command for one vertex, or a value of the last vertex only.
    // INTERNAL: no input, but the command keeps values in it while it runs.
    uint8_t use;
    int8_t n[2];
    // The instructions a write before the command needs to be seen by it.
    int8_t lead;
};

struct Command {
    const char* name;
    uint32_t code;
    uint8_t cycles;
    uint8_t fifo;  // the first of the three result registers
    const int (*ring)[3];
    struct Cell cells[MAXCELLS];
};

// The three FIFO entries, in the order they are read: N of the lower half, N of
// the upper half, and the lead.
static const int s_ringDpct[3][3] = {{5, 9, 14}, {NA, NA, NA}, {2, 0, 0}};
static const int s_ringNclip[3][3] = {{0, 1, 2}, {0, 1, 2}, {1, 2, 2}};

static const struct Command s_commands[] = {
    {"RTPS",
     COP2_RTPS(1, 0),
     15,
     0,
     0,
     {
         {0, 0, {0, 1}, 2},           // VXY0
         {1, 0, {2, NA}, 0},          // VZ0
         {CTRL(0), 0, {0, 0}, 0},     // RT11RT12
         {CTRL(1), 0, {1, 0}, 0},     // RT13RT21
         {CTRL(2), 0, {1, 2}, 0},     // RT22RT23
         {CTRL(3), 0, {0, 0}, 2},     // RT31RT32
         {CTRL(4), 0, {0, NA}, 0},    // RT33
         {CTRL(5), 0, {0, NA}, 0},    // TRX
         {CTRL(6), 0, {0, NA}, 0},    // TRY
         {CTRL(7), 0, {0, NA}, 2},    // TRZ
         {CTRL(24), 0, {5, NA}, 0},   // OFX
         {CTRL(25), 0, {6, NA}, 0},   // OFY
         {CTRL(26), 0, {5, NA}, 0},   // H
         {CTRL(27), 0, {9, NA}, 0},   // DQA
         {CTRL(28), 0, {8, NA}, 0},   // DQB
         {9, INTERNAL, {7, NA}, 0},   // IR1
         {10, INTERNAL, {7, NA}, 0},  // IR2
         {11, INTERNAL, {2, NA}, 0},  // IR3
         {END},
     }},
    {"RTPT",
     COP2_RTPT(1, 0),
     23,
     12,
     0,
     {
         {0, 1, {1, 2}, 2},            // VXY0
         {1, 1, {3, NA}, 0},           // VZ0
         {2, 2, {7, 8}, 0},            // VXY1
         {3, 2, {9, NA}, 0},           // VZ1
         {4, 4, {9, 10}, 0},           // VXY2
         {5, 4, {11, NA}, 0},          // VZ2
         {CTRL(0), 7, {6, 7}, 1},      // RT11RT12
         {CTRL(1), 7, {8, 9}, 0},      // RT13RT21
         {CTRL(2), 7, {10, 11}, 0},    // RT22RT23
         {CTRL(3), 7, {3, 4}, 2},      // RT31RT32
         {CTRL(4), 7, {5, NA}, 0},     // RT33
         {CTRL(5), 7, {6, NA}, 1},     // TRX
         {CTRL(6), 7, {9, NA}, 0},     // TRY
         {CTRL(7), 7, {3, NA}, 2},     // TRZ
         {CTRL(24), 7, {11, NA}, 0},   // OFX
         {CTRL(25), 7, {12, NA}, 0},   // OFY
         {CTRL(26), 7, {11, NA}, 0},   // H
         {CTRL(27), 0, {17, NA}, 0},   // DQA
         {CTRL(28), 0, {16, NA}, 0},   // DQB
         {9, INTERNAL, {15, NA}, 0},   // IR1
         {10, INTERNAL, {15, NA}, 0},  // IR2
         {11, INTERNAL, {8, NA}, 0},   // IR3
         {END},
     }},
    {"NCS",
     COP2_NCS(1, 1),
     14,
     0,
     0,
     {
         {0, 0, {0, 1}, 2},            // VXY0
         {1, 0, {2, NA}, 0},           // VZ0
         {CTRL(8), 0, {0, 0}, 2},      // L11L12
         {CTRL(9), 0, {0, 0}, 1},      // L13L21
         {CTRL(10), 0, {0, 0}, 0},     // L22L23
         {CTRL(11), 0, {0, 1}, 0},     // L31L32
         {CTRL(12), 0, {2, NA}, 0},    // L33
         {CTRL(16), 0, {3, 4}, 0},     // LR1LR2
         {CTRL(17), 0, {5, 4}, 0},     // LR3LG1
         {CTRL(18), 0, {5, 6}, 0},     // LG2LG3
         {CTRL(19), 0, {6, 7}, 0},     // LB1LB2
         {CTRL(20), 0, {8, NA}, 0},    // LB3
         {CTRL(13), 0, {3, NA}, 0},    // RBK
         {CTRL(14), 0, {4, NA}, 0},    // GBK
         {CTRL(15), 0, {6, NA}, 0},    // BBK
         {6, 0, {NA, 10}, 0},          // RGBC
         {9, INTERNAL, {8, NA}, 0},    // IR1
         {10, INTERNAL, {9, NA}, 0},   // IR2
         {11, INTERNAL, {11, NA}, 0},  // IR3
         {END},
     }},
    {"NCCS",
     COP2_NCCS(1, 1),
     17,
     0,
     0,
     {
         {0, 0, {0, 1}, 2},            // VXY0
         {1, 0, {2, NA}, 0},           // VZ0
         {CTRL(8), 0, {0, 0}, 2},      // L11L12
         {CTRL(9), 0, {0, 0}, 1},      // L13L21
         {CTRL(10), 0, {0, 0}, 0},     // L22L23
         {CTRL(11), 0, {0, 1}, 0},     // L31L32
         {CTRL(12), 0, {2, NA}, 0},    // L33
         {CTRL(16), 0, {3, 4}, 0},     // LR1LR2
         {CTRL(17), 0, {5, 4}, 0},     // LR3LG1
         {CTRL(18), 0, {5, 6}, 0},     // LG2LG3
         {CTRL(19), 0, {6, 7}, 0},     // LB1LB2
         {CTRL(20), 0, {8, NA}, 0},    // LB3
         {CTRL(13), 0, {3, NA}, 0},    // RBK
         {CTRL(14), 0, {4, NA}, 0},    // GBK
         {CTRL(15), 0, {6, NA}, 0},    // BBK
         {6, 0, {11, 13}, 0},          // RGBC
         {9, INTERNAL, {12, NA}, 0},   // IR1
         {10, INTERNAL, {13, NA}, 0},  // IR2
         {11, INTERNAL, {14, NA}, 0},  // IR3
         {END},
     }},
    {"NCDS",
     COP2_NCDS(1, 1),
     19,
     0,
     0,
     {
         {0, 0, {0, 1}, 2},            // VXY0
         {1, 0, {2, NA}, 0},           // VZ0
         {CTRL(8), 0, {0, 0}, 2},      // L11L12
         {CTRL(9), 0, {0, 0}, 1},      // L13L21
         {CTRL(10), 0, {0, 0}, 0},     // L22L23
         {CTRL(11), 0, {0, 1}, 0},     // L31L32
         {CTRL(12), 0, {2, NA}, 0},    // L33
         {CTRL(16), 0, {3, 4}, 0},     // LR1LR2
         {CTRL(17), 0, {5, 4}, 0},     // LR3LG1
         {CTRL(18), 0, {5, 6}, 0},     // LG2LG3
         {CTRL(19), 0, {6, 7}, 0},     // LB1LB2
         {CTRL(20), 0, {8, NA}, 0},    // LB3
         {CTRL(13), 0, {3, NA}, 0},    // RBK
         {CTRL(14), 0, {4, NA}, 0},    // GBK
         {CTRL(15), 0, {6, NA}, 0},    // BBK
         {6, 0, {12, 15}, 0},          // RGBC
         {8, 0, {13, NA}, 0},          // IR0
         {CTRL(21), 0, {8, NA}, 0},    // RFC
         {CTRL(22), 0, {10, NA}, 0},   // GFC
         {CTRL(23), 0, {11, NA}, 0},   // BFC
         {9, INTERNAL, {13, NA}, 0},   // IR1
         {10, INTERNAL, {15, NA}, 0},  // IR2
         {11, INTERNAL, {16, NA}, 0},  // IR3
         {END},
     }},
    {"NCT",
     COP2_NCT(1, 1),
     30,
     20,
     0,
     {
         {0, 1, {0, 1}, 2},            // VXY0
         {1, 1, {2, NA}, 0},           // VZ0
         {2, 2, {4, 5}, 0},            // VXY1
         {3, 2, {6, NA}, 0},           // VZ1
         {4, 4, {9, 10}, 0},           // VXY2
         {5, 4, {11, NA}, 0},          // VZ2
         {CTRL(8), 7, {6, 7}, 2},      // L11L12
         {CTRL(9), 7, {8, 7}, 1},      // L13L21
         {CTRL(10), 7, {8, 9}, 0},     // L22L23
         {CTRL(11), 7, {9, 10}, 0},    // L31L32
         {CTRL(12), 7, {11, NA}, 0},   // L33
         {CTRL(16), 7, {19, 20}, 0},   // LR1LR2
         {CTRL(17), 7, {21, 21}, 0},   // LR3LG1
         {CTRL(18), 7, {22, 23}, 0},   // LG2LG3
         {CTRL(19), 7, {22, 23}, 0},   // LB1LB2
         {CTRL(20), 7, {24, NA}, 0},   // LB3
         {CTRL(13), 7, {19, NA}, 0},   // RBK
         {CTRL(14), 7, {21, NA}, 0},   // GBK
         {CTRL(15), 7, {22, NA}, 0},   // BBK
         {6, 7, {NA, 26}, 0},          // RGBC
         {9, INTERNAL, {24, NA}, 0},   // IR1
         {10, INTERNAL, {26, NA}, 0},  // IR2
         {11, INTERNAL, {27, NA}, 0},  // IR3
         {END},
     }},
    {"NCCT",
     COP2_NCCT(1, 1),
     39,
     20,
     0,
     {
         {0, 1, {0, 1}, 2},            // VXY0
         {1, 1, {2, NA}, 0},           // VZ0
         {2, 2, {4, 5}, 0},            // VXY1
         {3, 2, {6, NA}, 0},           // VZ1
         {4, 4, {9, 10}, 0},           // VXY2
         {5, 4, {11, NA}, 0},          // VZ2
         {CTRL(8), 7, {6, 7}, 2},      // L11L12
         {CTRL(9), 7, {8, 7}, 1},      // L13L21
         {CTRL(10), 7, {8, 9}, 0},     // L22L23
         {CTRL(11), 7, {9, 10}, 0},    // L31L32
         {CTRL(12), 7, {11, NA}, 0},   // L33
         {CTRL(16), 7, {19, 20}, 0},   // LR1LR2
         {CTRL(17), 7, {21, 21}, 0},   // LR3LG1
         {CTRL(18), 7, {22, 23}, 0},   // LG2LG3
         {CTRL(19), 7, {22, 23}, 0},   // LB1LB2
         {CTRL(20), 7, {24, NA}, 0},   // LB3
         {CTRL(13), 7, {19, NA}, 0},   // RBK
         {CTRL(14), 7, {21, NA}, 0},   // GBK
         {CTRL(15), 7, {22, NA}, 0},   // BBK
         {6, 7, {33, 35}, 0},          // RGBC
         {9, INTERNAL, {34, NA}, 0},   // IR1
         {10, INTERNAL, {35, NA}, 0},  // IR2
         {11, INTERNAL, {36, NA}, 0},  // IR3
         {END},
     }},
    {"NCDT",
     COP2_NCDT(1, 1),
     44,
     20,
     0,
     {
         {0, 1, {0, 1}, 2},            // VXY0
         {1, 1, {2, NA}, 0},           // VZ0
         {2, 2, {4, 5}, 0},            // VXY1
         {3, 2, {6, NA}, 0},           // VZ1
         {4, 4, {9, 10}, 0},           // VXY2
         {5, 4, {11, NA}, 0},          // VZ2
         {CTRL(8), 7, {6, 7}, 2},      // L11L12
         {CTRL(9), 7, {8, 7}, 1},      // L13L21
         {CTRL(10), 7, {8, 9}, 0},     // L22L23
         {CTRL(11), 7, {9, 10}, 0},    // L31L32
         {CTRL(12), 7, {11, NA}, 0},   // L33
         {CTRL(16), 7, {19, 20}, 0},   // LR1LR2
         {CTRL(17), 7, {21, 21}, 0},   // LR3LG1
         {CTRL(18), 7, {22, 23}, 0},   // LG2LG3
         {CTRL(19), 7, {22, 23}, 0},   // LB1LB2
         {CTRL(20), 7, {24, NA}, 0},   // LB3
         {CTRL(13), 7, {19, NA}, 0},   // RBK
         {CTRL(14), 7, {21, NA}, 0},   // GBK
         {CTRL(15), 7, {22, NA}, 0},   // BBK
         {6, 7, {37, 40}, 0},          // RGBC
         {8, 7, {38, NA}, 0},          // IR0
         {CTRL(21), 7, {33, NA}, 0},   // RFC
         {CTRL(22), 7, {34, NA}, 0},   // GFC
         {CTRL(23), 7, {36, NA}, 0},   // BFC
         {9, INTERNAL, {38, NA}, 0},   // IR1
         {10, INTERNAL, {39, NA}, 0},  // IR2
         {11, INTERNAL, {41, NA}, 0},  // IR3
         {END},
     }},
    {"CC",
     COP2_CC(1, 1),
     11,
     0,
     0,
     {
         {9, 0, {6, NA}, 2},         // IR1
         {10, 0, {7, NA}, 1},        // IR2
         {11, 0, {8, NA}, 0},        // IR3
         {CTRL(16), 0, {0, 0}, 2},   // LR1LR2
         {CTRL(17), 0, {0, 0}, 1},   // LR3LG1
         {CTRL(18), 0, {0, 0}, 0},   // LG2LG3
         {CTRL(19), 0, {0, 1}, 0},   // LB1LB2
         {CTRL(20), 0, {2, NA}, 0},  // LB3
         {CTRL(13), 0, {0, NA}, 2},  // RBK
         {CTRL(14), 0, {0, NA}, 1},  // GBK
         {CTRL(15), 0, {0, NA}, 0},  // BBK
         {6, 0, {5, 7}, 0},          // RGBC
         {END},
     }},
    {"CDP",
     COP2_CDP(1, 1),
     13,
     0,
     0,
     {
         {9, 0, {7, NA}, 2},         // IR1
         {10, 0, {9, NA}, 1},        // IR2
         {11, 0, {10, NA}, 0},       // IR3
         {CTRL(16), 0, {0, 0}, 2},   // LR1LR2
         {CTRL(17), 0, {0, 0}, 1},   // LR3LG1
         {CTRL(18), 0, {0, 0}, 0},   // LG2LG3
         {CTRL(19), 0, {0, 1}, 0},   // LB1LB2
         {CTRL(20), 0, {2, NA}, 0},  // LB3
         {CTRL(13), 0, {0, NA}, 2},  // RBK
         {CTRL(14), 0, {0, NA}, 1},  // GBK
         {CTRL(15), 0, {0, NA}, 0},  // BBK
         {6, 0, {6, 9}, 0},          // RGBC
         {8, 0, {7, NA}, 0},         // IR0
         {CTRL(21), 0, {2, NA}, 0},  // RFC
         {CTRL(22), 0, {4, NA}, 0},  // GFC
         {CTRL(23), 0, {5, NA}, 0},  // BFC
         {END},
     }},
    {"DPCS",
     COP2_DPCS(1, 0),
     8,
     0,
     0,
     {
         {6, 0, {1, 4}, 2},          // RGBC
         {8, 0, {2, NA}, 0},         // IR0
         {CTRL(21), 0, {0, NA}, 2},  // RFC
         {CTRL(22), 0, {0, NA}, 1},  // GFC
         {CTRL(23), 0, {0, NA}, 0},  // BFC
         {END},
     }},
    {"DPCT",
     COP2_DPCT(1, 0),
     17,
     20,
     s_ringDpct,
     {
         {20, 1, {14, NA}, 2},       // RGB0
         {21, 2, {14, NA}, 2},       // RGB1
         {22, 4, {14, NA}, 2},       // RGB2
         {6, 7, {NA, 13}, 0},        // RGBC
         {8, 7, {11, NA}, 0},        // IR0
         {CTRL(21), 7, {6, NA}, 2},  // RFC
         {CTRL(22), 7, {7, NA}, 1},  // GFC
         {CTRL(23), 7, {9, NA}, 0},  // BFC
         {END},
     }},
    {"DCPL",
     COP2_DCPL(1, 0),
     8,
     0,
     0,
     {
         {6, 0, {1, 4}, 2},          // RGBC
         {8, 0, {2, NA}, 0},         // IR0
         {9, 0, {2, NA}, 2},         // IR1
         {10, 0, {3, NA}, 1},        // IR2
         {11, 0, {5, NA}, 0},        // IR3
         {CTRL(21), 0, {0, NA}, 2},  // RFC
         {CTRL(22), 0, {0, NA}, 1},  // GFC
         {CTRL(23), 0, {0, NA}, 0},  // BFC
         {END},
     }},
    {"INTPL",
     COP2_INTPL(1, 0),
     8,
     0,
     0,
     {
         {6, 0, {NA, 4}, 0},         // RGBC
         {8, 0, {2, NA}, 0},         // IR0
         {9, 0, {2, NA}, 2},         // IR1
         {10, 0, {3, NA}, 1},        // IR2
         {11, 0, {5, NA}, 0},        // IR3
         {CTRL(21), 0, {0, NA}, 2},  // RFC
         {CTRL(22), 0, {0, NA}, 1},  // GFC
         {CTRL(23), 0, {0, NA}, 0},  // BFC
         {END},
     }},
    {"SQR",
     COP2_SQR(1, 0),
     5,
     0,
     0,
     {
         {9, 0, {0, NA}, 2},   // IR1
         {10, 0, {1, NA}, 1},  // IR2
         {11, 0, {2, NA}, 0},  // IR3
         {END},
     }},
    {"OP",
     COP2_OP_CP(1, 0),
     6,
     0,
     0,
     {
         {9, 0, {1, NA}, 0},        // IR1
         {10, 0, {3, NA}, 1},       // IR2
         {11, 0, {2, NA}, 2},       // IR3
         {CTRL(0), 0, {0, NA}, 1},  // RT11RT12
         {CTRL(2), 0, {0, NA}, 2},  // RT22RT23
         {CTRL(4), 0, {0, NA}, 1},  // RT33
         {END},
     }},
    {"NCLIP",
     COP2_NCLIP,
     8,
     0,
     s_ringNclip,
     {
         {12, 0, {2, 2}, 2},  // SXY0
         {13, 0, {2, 2}, 2},  // SXY1
         {14, 0, {2, 2}, 2},  // SXY2
         {END},
     }},
    {"AVSZ3",
     COP2_AVSZ3,
     5,
     0,
     0,
     {
         {17, 0, {0, NA}, 2},        // SZ1
         {18, 0, {0, NA}, 1},        // SZ2
         {19, 0, {0, NA}, 0},        // SZ3
         {CTRL(29), 0, {0, NA}, 2},  // ZSF3
         {END},
     }},
    {"AVSZ4",
     COP2_AVSZ4,
     6,
     0,
     0,
     {
         {16, 0, {0, NA}, 0},        // SZ0
         {17, 0, {0, NA}, 2},        // SZ1
         {18, 0, {0, NA}, 1},        // SZ2
         {19, 0, {0, NA}, 0},        // SZ3
         {CTRL(30), 0, {0, NA}, 2},  // ZSF4
         {END},
     }},
    {"GPF",
     COP2_GPF(1, 0),
     5,
     0,
     0,
     {
         {8, 0, {0, NA}, 2},   // IR0
         {9, 0, {0, NA}, 2},   // IR1
         {10, 0, {1, NA}, 1},  // IR2
         {11, 0, {2, NA}, 0},  // IR3
         {6, 0, {NA, 1}, 0},   // RGBC
         {END},
     }},
    {"GPL",
     COP2_GPL(1, 0),
     5,
     0,
     0,
     {
         {8, 0, {0, NA}, 2},   // IR0
         {9, 0, {0, NA}, 2},   // IR1
         {10, 0, {1, NA}, 1},  // IR2
         {11, 0, {2, NA}, 0},  // IR3
         {25, 0, {0, NA}, 2},  // MAC1
         {26, 0, {1, NA}, 1},  // MAC2
         {27, 0, {2, NA}, 0},  // MAC3
         {6, 0, {NA, 1}, 0},   // RGBC
         {END},
     }},
    {"MVMVA(RT,V0,TR)",
     COP2_MVMVA(1, 0, 0, 0, 0),
     8,
     0,
     0,
     {
         {0, 0, {0, 1}, 2},         // VXY0
         {1, 0, {2, NA}, 0},        // VZ0
         {CTRL(0), 0, {0, 0}, 2},   // RT11RT12
         {CTRL(1), 0, {0, 0}, 1},   // RT13RT21
         {CTRL(2), 0, {0, 0}, 0},   // RT22RT23
         {CTRL(3), 0, {0, 1}, 0},   // RT31RT32
         {CTRL(4), 0, {2, NA}, 0},  // RT33
         {CTRL(5), 0, {0, NA}, 2},  // TRX
         {CTRL(6), 0, {0, NA}, 1},  // TRY
         {CTRL(7), 0, {0, NA}, 0},  // TRZ
         {END},
     }},
    {"MVMVA(LL,V0,BK)",
     COP2_MVMVA(1, 1, 0, 1, 0),
     8,
     0,
     0,
     {
         {0, 0, {0, 1}, 2},          // VXY0
         {1, 0, {2, NA}, 0},         // VZ0
         {CTRL(8), 0, {0, 0}, 2},    // L11L12
         {CTRL(9), 0, {0, 0}, 1},    // L13L21
         {CTRL(10), 0, {0, 0}, 0},   // L22L23
         {CTRL(11), 0, {0, 1}, 0},   // L31L32
         {CTRL(12), 0, {2, NA}, 0},  // L33
         {CTRL(13), 0, {0, NA}, 2},  // RBK
         {CTRL(14), 0, {0, NA}, 1},  // GBK
         {CTRL(15), 0, {0, NA}, 0},  // BBK
         {END},
     }},
    {"MVMVA(LC,IR,BK)",
     COP2_MVMVA(1, 2, 3, 1, 0),
     8,
     0,
     0,
     {
         {9, 0, {2, NA}, 2},         // IR1
         {10, 0, {3, NA}, 1},        // IR2
         {11, 0, {5, NA}, 0},        // IR3
         {CTRL(16), 0, {0, 0}, 2},   // LR1LR2
         {CTRL(17), 0, {0, 0}, 1},   // LR3LG1
         {CTRL(18), 0, {0, 0}, 0},   // LG2LG3
         {CTRL(19), 0, {0, 1}, 0},   // LB1LB2
         {CTRL(20), 0, {2, NA}, 0},  // LB3
         {CTRL(13), 0, {0, NA}, 2},  // RBK
         {CTRL(14), 0, {0, NA}, 1},  // GBK
         {CTRL(15), 0, {0, NA}, 0},  // BBK
         {END},
     }},
};
