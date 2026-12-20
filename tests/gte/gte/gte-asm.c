// GTE from assembly: cop2.inc in gte-asm.s, cop2.h and cop2.inc in
// gte-asm-pp.S. The command macros must encode what cop2.h's encoders do, the
// register moves by name must assemble to the numbered instructions, and the
// two assembly triangles must compute what the same commands do from C.

#ifndef GTE_ASM_DECLS_DEFINED
#define GTE_ASM_DECLS_DEFINED

extern const uint32_t gte_asm_ops[], gte_asm_ops_end[];
extern const uint32_t gte_asm_pp_ops[], gte_asm_pp_ops_end[];
extern const uint32_t gte_asm_moves[], gte_asm_moves_end[];
uint32_t gte_asm_pp_flag_bits(void);
void gte_asm_triangle(const int16_t verts[12], uint32_t out[5]);
void gte_asm_pp_triangle(const int16_t verts[12], uint32_t out[5]);

// The order of gte_asm_ops in gte-asm.s.
static const uint32_t gte_asm_expected_ops[] = {
    COP2_RTPS(0, 0),
    COP2_RTPS(1, 1),
    COP2_RTPT(1, 0),
    COP2_RTPT(0, 1),
    COP2_NCLIP,
    COP2_OP_CP(1, 0),
    COP2_OP_CP(0, 1),
    COP2_DPCS(1, 0),
    COP2_DPCT(1, 0),
    COP2_DCPL(1, 0),
    COP2_INTPL(1, 0),
    COP2_MVMVA(1, COP2_MX_RT, COP2_V_V0, COP2_CV_TR, 0),
    COP2_MVMVA(1, COP2_MX_LL, COP2_V_IR, COP2_CV_BK, 1),
    COP2_MVMVA(0, COP2_MX_LC, COP2_V_V2, COP2_CV_NONE, 0),
    COP2_MVMVA(1, COP2_MX_BAD, COP2_V_V1, COP2_CV_FC, 1),
    COP2_NCS(1, 1),
    COP2_NCT(1, 1),
    COP2_NCCS(1, 1),
    COP2_NCCT(1, 1),
    COP2_NCDS(1, 1),
    COP2_NCDT(1, 1),
    COP2_CC(1, 1),
    COP2_CDP(1, 1),
    COP2_SQR(0, 0),
    COP2_SQR(1, 0),
    COP2_AVSZ3,
    COP2_AVSZ4,
    COP2_GPF(1, 0),
    COP2_GPL(1, 0),
};

#define GTE_ASM_NOPS (sizeof(gte_asm_expected_ops) / sizeof(gte_asm_expected_ops[0]))

// Three vertices, front-facing after the transform below.
static const int16_t gte_asm_verts[12] __attribute__((aligned(4))) = {
    -100, -50, 300, 0x1111,
    120, -80, 400, 0x2222,
    10, 90, 500, 0x3333,
};

static void gte_asm_scene(void) {
    gte_set_identity_rotation();
    gte_set_translation(0, 0, 0);
    gte_set_screen(160 << 16, 120 << 16, 200);
    cop2_putc(COP2_ZSF3, 0x555);
}

// The same three commands from C.
static void gte_asm_triangle_c(const int16_t verts[12], uint32_t out[5]) {
    const uint32_t *w = (const uint32_t *)verts;
    cop2_put(COP2_VXY0, w[0]);
    cop2_put(COP2_VZ0, w[1]);
    cop2_put(COP2_VXY1, w[2]);
    cop2_put(COP2_VZ1, w[3]);
    cop2_put(COP2_VXY2, w[4]);
    cop2_put(COP2_VZ2, w[5]);
    cop2_cmd(COP2_RTPT(1, 0));
    cop2_get(COP2_SXY0, out[0]);
    cop2_get(COP2_SXY1, out[1]);
    cop2_get(COP2_SXY2, out[2]);
    cop2_cmd(COP2_NCLIP);
    cop2_get(COP2_MAC0, out[3]);
    cop2_cmd(COP2_AVSZ3);
    cop2_get(COP2_OTZ, out[4]);
}

#endif  // GTE_ASM_DECLS_DEFINED

// clang-format off

CESTER_TEST(asm_ops_encode_like_cop2_h, gte_tests,
    cester_assert_uint_eq(GTE_ASM_NOPS, gte_asm_ops_end - gte_asm_ops);
    for (unsigned i = 0; i < GTE_ASM_NOPS; i++) {
        cester_assert_uint_eq((0x4a000000 | gte_asm_expected_ops[i]), gte_asm_ops[i]);
    }
)

CESTER_TEST(asm_pp_ops_encode_like_cop2_h, gte_tests,
    cester_assert_uint_eq(GTE_ASM_NOPS, gte_asm_pp_ops_end - gte_asm_pp_ops);
    for (unsigned i = 0; i < GTE_ASM_NOPS; i++) {
        cester_assert_uint_eq((0x4a000000 | gte_asm_expected_ops[i]), gte_asm_pp_ops[i]);
    }
)

CESTER_TEST(asm_moves_by_name, gte_tests,
    cester_assert_uint_eq(12, gte_asm_moves_end - gte_asm_moves);
    for (unsigned i = 0; i < 12; i += 2) {
        cester_assert_uint_eq(gte_asm_moves[i + 1], gte_asm_moves[i]);
    }
)

CESTER_TEST(asm_pp_flag_bits, gte_tests,
    cester_assert_uint_eq((COP2_FLAG_ERROR | COP2_FLAG_IR0_SAT), gte_asm_pp_flag_bits());
)

CESTER_TEST(asm_triangle, gte_tests,
    uint32_t c[5], s[5], pp[5];
    gte_asm_scene();
    gte_asm_triangle_c(gte_asm_verts, c);
    gte_asm_triangle(gte_asm_verts, s);
    gte_asm_pp_triangle(gte_asm_verts, pp);
    cester_assert_true((int32_t)c[3] > 0);
    cester_assert_uint_ne(0, c[4]);
    for (unsigned i = 0; i < 5; i++) {
        cester_assert_uint_eq(c[i], s[i]);
        cester_assert_uint_eq(c[i], pp[i]);
    }
)
