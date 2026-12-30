// GTE instruction encoding tests: systematic sweep of bitfield parameters.

#ifndef MVMVA_HELPERS_DEFINED
#define MVMVA_HELPERS_DEFINED

// Everything MVMVA can read, in register order.
struct mvmva_scene {
    int16_t matrix[3][3][3];    // RT, LL, LC
    int16_t vector[4][3];       // V0, V1, V2, IR
    int32_t translation[3][3];  // TR, BK, FC
    int16_t ir0;
    uint8_t r;  // red of RGBC
};

static inline uint32_t mvmva_pack(int16_t low, int16_t high) {
    return ((uint32_t)(uint16_t)high << 16) | (uint16_t)low;
}

static void mvmva_load(const struct mvmva_scene* s) {
#define MVMVA_LOAD(M, T, R0, R1, R2, R3, R4, T0, T1, T2)               \
    cop2_putc(R0, mvmva_pack(s->matrix[M][0][0], s->matrix[M][0][1])); \
    cop2_putc(R1, mvmva_pack(s->matrix[M][0][2], s->matrix[M][1][0])); \
    cop2_putc(R2, mvmva_pack(s->matrix[M][1][1], s->matrix[M][1][2])); \
    cop2_putc(R3, mvmva_pack(s->matrix[M][2][0], s->matrix[M][2][1])); \
    cop2_putc(R4, (uint16_t)s->matrix[M][2][2]);                       \
    cop2_putc(T0, s->translation[T][0]);                               \
    cop2_putc(T1, s->translation[T][1]);                               \
    cop2_putc(T2, s->translation[T][2])
    MVMVA_LOAD(0, 0, 0, 1, 2, 3, 4, 5, 6, 7);
    MVMVA_LOAD(1, 1, 8, 9, 10, 11, 12, 13, 14, 15);
    MVMVA_LOAD(2, 2, 16, 17, 18, 19, 20, 21, 22, 23);
#undef MVMVA_LOAD
    cop2_put(0, mvmva_pack(s->vector[0][0], s->vector[0][1]));
    cop2_put(1, s->vector[0][2]);
    cop2_put(2, mvmva_pack(s->vector[1][0], s->vector[1][1]));
    cop2_put(3, s->vector[1][2]);
    cop2_put(4, mvmva_pack(s->vector[2][0], s->vector[2][1]));
    cop2_put(5, s->vector[2][2]);
    cop2_put(6, s->r);
    cop2_put(8, s->ir0);
    cop2_put(9, s->vector[3][0]);
    cop2_put(10, s->vector[3][1]);
    cop2_put(11, s->vector[3][2]);
    gte_clear_flag();
}

// The matrix a command multiplies by. mx=3 has no matrix of its own and picks
// up -R*10h, +R*10h and IR0, then RT13 three times, then RT22 three times.
static int32_t mvmva_element(const struct mvmva_scene* s, int mx, int row, int col) {
    if (mx != 3) return s->matrix[mx][row][col];
    if (row == 1) return s->matrix[0][0][2];
    if (row == 2) return s->matrix[0][1][1];
    return col == 0 ? -(s->r * 0x10) : col == 1 ? s->r * 0x10 : s->ir0;
}

// Compares MAC1-3, IR1-3 and FLAG after a sf=1, lm=0 command with
// (T*1000h + M1*V1 + M2*V2 + M3*V3) SAR 12. With cv=2 the sum starts over
// after its first two terms, so only M2*V2 + M3*V3 is left. The scenes keep
// every sum inside 32 bits and every result inside 16, so no flag is set.
static int mvmva_mismatches(const struct mvmva_scene* s, int mx, int v, int cv) {
    int32_t mac[3], ir[3];
    cop2_get(25, mac[0]);
    cop2_get(26, mac[1]);
    cop2_get(27, mac[2]);
    cop2_get(9, ir[0]);
    cop2_get(10, ir[1]);
    cop2_get(11, ir[2]);
    uint32_t flag = gte_read_flag();
    int bad = flag != 0;
    int32_t want[3];
    for (int row = 0; row < 3; row++) {
        int32_t sum = 0;
        if (cv < 2) sum = s->translation[cv][row] * 0x1000;
        if (cv != 2) sum += mvmva_element(s, mx, row, 0) * s->vector[v][0];
        sum += mvmva_element(s, mx, row, 1) * s->vector[v][1];
        sum += mvmva_element(s, mx, row, 2) * s->vector[v][2];
        want[row] = sum >> 12;
        if (mac[row] != want[row] || ir[row] != want[row]) bad = 1;
    }
    if (bad) {
        ramsyscall_printf("MVMVA mx=%d v=%d cv=%d: MAC=(%d,%d,%d) IR=(%d,%d,%d) FLAG=0x%08x, expected (%d,%d,%d)\n", mx,
                          v, cv, mac[0], mac[1], mac[2], ir[0], ir[1], ir[2], flag, want[0], want[1], want[2]);
    }
    return bad;
}

#endif

// Runs one command from a freshly loaded scene and counts it if it is wrong.
// A macro at file scope, because cop2_cmd needs a compile-time constant and
// cester includes __BASE_FILE__ twice.
#define MVMVA_T(mx, v, cv)                                 \
    do {                                                   \
        mvmva_load(&scene);                                \
        cop2_cmd(COP2_MVMVA(1, mx, v, cv, 0));             \
        mismatches += mvmva_mismatches(&scene, mx, v, cv); \
    } while (0)
//
// The GTE command word is a 25-bit immediate with fields:
//   [fake:5][sf:1][mx:2][v:2][cv:2][pad:2][lm:1][pad:4][fn:6]
//
// These tests verify:
// 1. The "fake" field (bits 24-20) is ignored by hardware
// 2. sf=0 vs sf=1 behavior for each function code
// 3. lm=0 vs lm=1 behavior for each function code
// 4. All MVMVA mx/v/cv combinations produce results
// 5. Unused bitfield values don't crash

// ==========================================================================
// Fake field is ignored by hardware
// ==========================================================================

// Run RTPS with fake=0 (non-standard) and verify same result as fake=1
// clang-format off

CESTER_TEST(enc_fake_field_ignored_rtps, gte_tests,
    gte_set_identity_rotation();
    gte_set_translation(0, 0, 1000);
    gte_set_screen(160 << 16, 120 << 16, 200);
    cop2_put(0, 0);
    cop2_put(1, 0);

    // Standard encoding: fake=1, sf=1
    gte_clear_flag();
    cop2_cmd(COP2_RTPS(1, 0));
    uint32_t sxy2_std;
    cop2_get(14, sxy2_std);

    // Non-standard: fake=0, same sf/fn
    cop2_put(0, 0);
    cop2_put(1, 0);
    gte_clear_flag();
    cop2_cmd(COP2_OP(0, 1, 0, 0, 0, 0, COP2_FN_RTPS));
    uint32_t sxy2_alt;
    cop2_get(14, sxy2_alt);

    cester_assert_uint_eq(sxy2_std, sxy2_alt);
)

// Run GPF with fake=31 (max) vs standard fake=25
CESTER_TEST(enc_fake_field_ignored_gpf, gte_tests,
    cop2_put(8, 0x1000);
    cop2_put(9, 100);
    cop2_put(10, 200);
    cop2_put(11, 300);
    cop2_put(6, 0x00808080);

    gte_clear_flag();
    cop2_cmd(COP2_GPF(1, 0));
    int32_t mac1_std;
    cop2_get(25, mac1_std);

    cop2_put(8, 0x1000);
    cop2_put(9, 100);
    cop2_put(10, 200);
    cop2_put(11, 300);
    cop2_put(6, 0x00808080);
    gte_clear_flag();
    cop2_cmd(COP2_OP(31, 1, 0, 0, 0, 0, COP2_FN_GPF));
    int32_t mac1_alt;
    cop2_get(25, mac1_alt);

    cester_assert_int_eq(mac1_std, mac1_alt);
)

// ==========================================================================
// sf=0 vs sf=1 for each instruction
// ==========================================================================

// GPF: sf changes shift behavior
CESTER_TEST(enc_gpf_sf_difference, gte_tests,
    cop2_put(8, 0x1000);
    cop2_put(9, 0x1000);
    cop2_put(10, 0x1000);
    cop2_put(11, 0x1000);
    cop2_put(6, 0x00808080);

    // sf=1: MAC = (IR0*IR) >> 12 = (0x1000*0x1000)>>12 = 0x1000
    gte_clear_flag();
    cop2_cmd(COP2_GPF(1, 0));
    int32_t mac1_sf1;
    cop2_get(25, mac1_sf1);

    cop2_put(8, 0x1000);
    cop2_put(9, 0x1000);
    cop2_put(10, 0x1000);
    cop2_put(11, 0x1000);
    cop2_put(6, 0x00808080);

    // sf=0: MAC = IR0*IR = 0x1000*0x1000 = 0x1000000
    gte_clear_flag();
    cop2_cmd(COP2_GPF(0, 0));
    int32_t mac1_sf0;
    cop2_get(25, mac1_sf0);

    cester_assert_int_eq(0x1000, mac1_sf1);
    cester_assert_int_eq(0x1000000, mac1_sf0);
)

// SQR: sf changes shift
CESTER_TEST(enc_sqr_sf_difference, gte_tests,
    cop2_put(9, 0x100);
    cop2_put(10, 0x100);
    cop2_put(11, 0x100);

    gte_clear_flag();
    cop2_cmd(COP2_SQR(1, 0));
    int32_t mac1_sf1;
    cop2_get(25, mac1_sf1);

    cop2_put(9, 0x100);
    cop2_put(10, 0x100);
    cop2_put(11, 0x100);
    gte_clear_flag();
    cop2_cmd(COP2_SQR(0, 0));
    int32_t mac1_sf0;
    cop2_get(25, mac1_sf0);

    // sf=1: (0x100*0x100)>>12 = 0x10000>>12 = 0x10
    // sf=0: 0x100*0x100 = 0x10000
    cester_assert_int_eq(0x10, mac1_sf1);
    cester_assert_int_eq(0x10000, mac1_sf0);
)

// OP: sf changes shift
CESTER_TEST(enc_op_sf_difference, gte_tests,
    cop2_putc(0, 0x00001000);
    cop2_putc(2, 0x00002000);
    cop2_putc(4, 0x1000);
    cop2_put(9, 100);
    cop2_put(10, 0);
    cop2_put(11, 0);

    gte_clear_flag();
    cop2_cmd(COP2_OP_CP(1, 0));
    int32_t mac2_sf1;
    cop2_get(26, mac2_sf1);

    cop2_put(9, 100);
    cop2_put(10, 0);
    cop2_put(11, 0);
    gte_clear_flag();
    cop2_cmd(COP2_OP_CP(0, 0));
    int32_t mac2_sf0;
    cop2_get(26, mac2_sf0);

    // sf=1: MAC2 = (R33*IR1 - R11*IR3)>>12 = (0x1000*100 - 0x1000*0)>>12 = 100
    // sf=0: MAC2 = R33*IR1 - R11*IR3 = 0x1000*100 = 409600
    cester_assert_int_eq(100, mac2_sf1);
    cester_assert_int_eq(409600, mac2_sf0);
)

// ==========================================================================
// lm=0 vs lm=1 for each instruction
// ==========================================================================

// SQR: lm=1 clamps IR to [0, 0x7fff]
CESTER_TEST(enc_sqr_lm_difference, gte_tests,
    cop2_put(9, 0x2000);  // 2.0
    cop2_put(10, 0x2000);
    cop2_put(11, 0x2000);

    // sf=1, lm=0: 2.0^2 = 4.0 = 0x4000 (in range for signed)
    gte_clear_flag();
    cop2_cmd(COP2_SQR(1, 0));
    uint32_t ir1_lm0;
    cop2_get(9, ir1_lm0);

    cop2_put(9, 0x2000);
    cop2_put(10, 0x2000);
    cop2_put(11, 0x2000);

    // sf=1, lm=1: same result since 0x4000 > 0 (lm=1 only clamps negative to 0)
    gte_clear_flag();
    cop2_cmd(COP2_SQR(1, 1));
    uint32_t ir1_lm1;
    cop2_get(9, ir1_lm1);

    // Both should be 0x4000 since result is positive
    cester_assert_uint_eq(0x4000, ir1_lm0);
    cester_assert_uint_eq(0x4000, ir1_lm1);
)

// ==========================================================================
// MVMVA: all mx/v/cv combinations (4 x 4 x 4 = 64 combos)
// ==========================================================================

// All 64 MVMVA parameter combinations against the documented sum.
CESTER_TEST(enc_mvmva_full_sweep, gte_tests,
    static const struct mvmva_scene scene = {
        {{{0x1000, 0x0800, 0x0400}, {0x0200, 0x1000, 0x0800}, {0x0400, 0x0200, 0x1000}},
         {{0x0800, 0x0400, 0x0200}, {0x0100, 0x0800, 0x0400}, {0x0200, 0x0100, 0x0800}},
         {{0x0400, 0x0200, 0x0100}, {0x0080, 0x0400, 0x0200}, {0x0100, 0x0080, 0x0400}}},
        {{0x100, 0x200, 0x300}, {0x400, 0x500, 0x600}, {0x700, 0x800, 0x900}, {0x100, 0x200, 0x300}},
        {{100, 200, 300}, {400, 500, 600}, {700, 800, 900}},
        0x0800,
        0xc0,
    };
    int mismatches = 0;

    // All 64 MVMVA combos unrolled (cop2_cmd requires compile-time constants).
    MVMVA_T(0,0,0); MVMVA_T(0,0,1); MVMVA_T(0,0,2); MVMVA_T(0,0,3);
    MVMVA_T(0,1,0); MVMVA_T(0,1,1); MVMVA_T(0,1,2); MVMVA_T(0,1,3);
    MVMVA_T(0,2,0); MVMVA_T(0,2,1); MVMVA_T(0,2,2); MVMVA_T(0,2,3);
    MVMVA_T(0,3,0); MVMVA_T(0,3,1); MVMVA_T(0,3,2); MVMVA_T(0,3,3);
    MVMVA_T(1,0,0); MVMVA_T(1,0,1); MVMVA_T(1,0,2); MVMVA_T(1,0,3);
    MVMVA_T(1,1,0); MVMVA_T(1,1,1); MVMVA_T(1,1,2); MVMVA_T(1,1,3);
    MVMVA_T(1,2,0); MVMVA_T(1,2,1); MVMVA_T(1,2,2); MVMVA_T(1,2,3);
    MVMVA_T(1,3,0); MVMVA_T(1,3,1); MVMVA_T(1,3,2); MVMVA_T(1,3,3);
    MVMVA_T(2,0,0); MVMVA_T(2,0,1); MVMVA_T(2,0,2); MVMVA_T(2,0,3);
    MVMVA_T(2,1,0); MVMVA_T(2,1,1); MVMVA_T(2,1,2); MVMVA_T(2,1,3);
    MVMVA_T(2,2,0); MVMVA_T(2,2,1); MVMVA_T(2,2,2); MVMVA_T(2,2,3);
    MVMVA_T(2,3,0); MVMVA_T(2,3,1); MVMVA_T(2,3,2); MVMVA_T(2,3,3);
    MVMVA_T(3,0,0); MVMVA_T(3,0,1); MVMVA_T(3,0,2); MVMVA_T(3,0,3);
    MVMVA_T(3,1,0); MVMVA_T(3,1,1); MVMVA_T(3,1,2); MVMVA_T(3,1,3);
    MVMVA_T(3,2,0); MVMVA_T(3,2,1); MVMVA_T(3,2,2); MVMVA_T(3,2,3);
    MVMVA_T(3,3,0); MVMVA_T(3,3,1); MVMVA_T(3,3,2); MVMVA_T(3,3,3);
    cester_assert_int_eq(0, mismatches);
)

// ==========================================================================
// MVMVA mx=3 (garbage matrix) with all vector/cv combinations
// ==========================================================================

CESTER_TEST(enc_mvmva_mx3_all_vectors, gte_tests,
    static const struct mvmva_scene scene = {
        {{{0x1000, 0x2000, 0x3000}, {0x4000, 0x5000, 0x6000}, {0x7000, -0x8000, 0x1000}}},
        {{0x100, 0x100, 0x100}, {0x200, 0x210, 0x200}, {0x300, 0x300, 0x320}, {0x400, 0x500, 0x600}},
        {{0}},
        0x0800,
        0xff,
    };
    int mismatches = 0;

    MVMVA_T(3,0,3); MVMVA_T(3,1,3); MVMVA_T(3,2,3); MVMVA_T(3,3,3);
    cester_assert_int_eq(0, mismatches);
)

// ==========================================================================
// MVMVA cv=2 (FC bug) with all three real matrices
// ==========================================================================

CESTER_TEST(enc_mvmva_cv2_all_matrices, gte_tests,
    static const struct mvmva_scene scene = {
        {{{0x1000, 0, 0}, {0, 0x1000, 0}, {0, 0, 0x1000}},
         {{0, 0, 0}, {0, 0, 0}, {0, 0, 0x1000}},
         {{0x1000, 0, 0}, {0, 0x1000, 0}, {0, 0, 0x1000}}},
        {{0x100, 0x200, 0x300}},
        {{0}, {0}, {0x1000, 0x2000, 0x3000}},
        0,
        0,
    };
    int mismatches = 0;

    MVMVA_T(0,0,2); MVMVA_T(1,0,2); MVMVA_T(2,0,2);
    cester_assert_int_eq(0, mismatches);
)

// ==========================================================================
// Instructions that ignore sf/lm should produce identical results
// ==========================================================================

// NCLIP ignores sf and lm
CESTER_TEST(enc_nclip_ignores_sf_lm, gte_tests,
    cop2_put(12, 0x00000000);
    cop2_put(13, 0x00000064);
    cop2_put(14, 0x00640000);

    gte_clear_flag();
    cop2_cmd(COP2_OP(20, 0, 0, 0, 0, 0, COP2_FN_NCLIP));  // standard
    int32_t mac0_std;
    cop2_get(24, mac0_std);

    cop2_put(12, 0x00000000);
    cop2_put(13, 0x00000064);
    cop2_put(14, 0x00640000);
    gte_clear_flag();
    cop2_cmd(COP2_OP(0, 1, 3, 3, 3, 1, COP2_FN_NCLIP));   // all bits set
    int32_t mac0_alt;
    cop2_get(24, mac0_alt);

    cester_assert_int_eq(mac0_std, mac0_alt);
)

// AVSZ3 ignores sf and lm (uses fixed >>12)
CESTER_TEST(enc_avsz3_ignores_sf_lm, gte_tests,
    cop2_put(17, 100);
    cop2_put(18, 200);
    cop2_put(19, 300);
    cop2_putc(29, 0x555);

    gte_clear_flag();
    cop2_cmd(COP2_AVSZ3);
    int32_t mac0_std;
    cop2_get(24, mac0_std);

    cop2_put(17, 100);
    cop2_put(18, 200);
    cop2_put(19, 300);
    cop2_putc(29, 0x555);
    gte_clear_flag();
    cop2_cmd(COP2_OP(0, 0, 3, 3, 3, 1, COP2_FN_AVSZ3));
    int32_t mac0_alt;
    cop2_get(24, mac0_alt);

    cester_assert_int_eq(mac0_std, mac0_alt);
)
