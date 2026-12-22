// clang-format off

// The far color step (FC - MAC) of the depth cue commands saturates its
// difference to -8000h..+7FFFh whatever the lm bit says. With lm = 1 only the
// last write to IR1-IR3 is limited to 0..+7FFFh.

#define FARCOLOR_COMMANDS 7

#ifndef FARCOLOR_HELPERS_DEFINED
#define FARCOLOR_HELPERS_DEFINED

typedef struct {
    int32_t mac[3];
    int32_t ir[3];
    uint32_t rgb;
    uint32_t flag;
} FarColor;

#define FARCOLOR_RUN(cmd)                                                  \
    do {                                                                   \
        if (sf) {                                                          \
            if (lm) { cop2_cmd(cmd(1, 1)); } else { cop2_cmd(cmd(1, 0)); } \
        } else {                                                           \
            if (lm) { cop2_cmd(cmd(0, 1)); } else { cop2_cmd(cmd(0, 0)); } \
        }                                                                  \
    } while (0)

// Every vector is 1.0 and every matrix is the identity, so each command enters
// the far color step with the color (or, for INTPL, with 1.0).
static void farColorRun(int command, int sf, int lm, int32_t fc, int32_t ir0, uint32_t rgb, FarColor *r) {
    gte_set_simple_light();
    cop2_putc(8, 0x1000);
    cop2_putc(10, 0x1000);
    gte_set_white_light_color();
    gte_set_zero_bk();
    gte_set_far_color(fc, fc, fc);
    cop2_put(0, 0x10001000);
    cop2_put(1, 0x1000);
    cop2_put(2, 0x10001000);
    cop2_put(3, 0x1000);
    cop2_put(4, 0x10001000);
    cop2_put(5, 0x1000);
    cop2_put(6, rgb);
    cop2_put(8, ir0);
    cop2_put(9, 0x1000);
    cop2_put(10, 0x1000);
    cop2_put(11, 0x1000);
    cop2_put(20, rgb);
    cop2_put(21, rgb);
    cop2_put(22, rgb);
    gte_clear_flag();
    switch (command) {
        case 0: FARCOLOR_RUN(COP2_NCDS); break;
        case 1: FARCOLOR_RUN(COP2_NCDT); break;
        case 2: FARCOLOR_RUN(COP2_CDP); break;
        case 3: FARCOLOR_RUN(COP2_DCPL); break;
        case 4: FARCOLOR_RUN(COP2_DPCS); break;
        case 5: FARCOLOR_RUN(COP2_DPCT); break;
        case 6: FARCOLOR_RUN(COP2_INTPL); break;
    }
    cop2_get(25, r->mac[0]);
    cop2_get(26, r->mac[1]);
    cop2_get(27, r->mac[2]);
    cop2_get(9, r->ir[0]);
    cop2_get(10, r->ir[1]);
    cop2_get(11, r->ir[2]);
    cop2_get(22, r->rgb);
    r->flag = gte_read_flag();
    ramsyscall_printf("far color cmd %d sf %d lm %d fc %d ir0 %x: MAC1 %d IR1 %d RGB2 %08x FLAG %08x\n", command, sf, lm,
                      fc, ir0, r->mac[0], r->ir[0], r->rgb, r->flag);
}

#endif  // FARCOLOR_HELPERS_DEFINED

// sf = 1. The color 0FF0h (INTPL: 1000h) is above the far color, so the
// difference is negative. Limited to 0 it would leave MAC1-3 at the color.
CESTER_TEST(farcolor_negative_difference_ignores_lm, gte_tests,
    for (int c = 0; c < FARCOLOR_COMMANDS; c++) {
        for (int lm = 0; lm < 2; lm++) {
            FarColor r;
            farColorRun(c, 1, lm, 0, 0x800, 0xffffff, &r);
            for (int i = 0; i < 3; i++) {
                cester_assert_int_eq(c == 6 ? 2048 : 2040, r.mac[i]);
                cester_assert_int_eq(c == 6 ? 2048 : 2040, r.ir[i]);
            }
            cester_assert_uint_eq(c == 6 ? 0x00808080 : 0x007f7f7f, r.rgb);
            cester_assert_uint_eq(0, r.flag);
        }
    }
)

// With IR0 = 1.5 the result itself is negative. MAC1-3 are the same for both
// lm, IR1-IR3 are limited to 0 with lm = 1, and only then are FLAG.24-22 set.
CESTER_TEST(farcolor_negative_result_obeys_lm, gte_tests,
    for (int c = 0; c < FARCOLOR_COMMANDS; c++) {
        for (int lm = 0; lm < 2; lm++) {
            FarColor r;
            farColorRun(c, 1, lm, 0, 0x1800, 0xffffff, &r);
            for (int i = 0; i < 3; i++) {
                cester_assert_int_eq(c == 6 ? -2048 : -2040, r.mac[i]);
                cester_assert_int_eq(lm ? 0 : c == 6 ? -2048 : -2040, r.ir[i]);
            }
            cester_assert_uint_eq(0, r.rgb);
            cester_assert_uint_eq(lm ? 0x81f80000 : 0x00380000, r.flag);
        }
    }
)

// A far color of -9000h or +9000h takes the difference past -8000h or +7FFFh:
// it stops there with either lm, and FLAG.24-22 are set.
CESTER_TEST(farcolor_difference_saturates_at_16_bits, gte_tests,
    for (int c = 0; c < FARCOLOR_COMMANDS; c++) {
        for (int lm = 0; lm < 2; lm++) {
            FarColor r;
            farColorRun(c, 1, lm, -0x9000, 0x800, 0xffffff, &r);
            for (int i = 0; i < 3; i++) {
                cester_assert_int_eq(c == 6 ? -12288 : -12304, r.mac[i]);
                cester_assert_int_eq(lm ? 0 : c == 6 ? -12288 : -12304, r.ir[i]);
            }
            cester_assert_uint_eq(0x81f80000, r.flag);
            farColorRun(c, 1, lm, 0x9000, 0x800, 0xffffff, &r);
            for (int i = 0; i < 3; i++) {
                cester_assert_int_eq(c == 6 ? 20479 : 20463, r.mac[i]);
                cester_assert_int_eq(c == 6 ? 20479 : 20463, r.ir[i]);
            }
            cester_assert_uint_eq(0x81f80000, r.flag);
        }
    }
)

// sf = 0: the difference is not shifted, so it saturates to -8000h.
CESTER_TEST(farcolor_negative_difference_unshifted, gte_tests,
    static const int32_t expected[] = {-50397184, -50397184, -50331648};
    for (int c = 4; c < FARCOLOR_COMMANDS; c++) {
        for (int lm = 0; lm < 2; lm++) {
            FarColor r;
            farColorRun(c, 0, lm, 0, 0x800, 0xffffff, &r);
            for (int i = 0; i < 3; i++) {
                cester_assert_int_eq(expected[c - 4], r.mac[i]);
                cester_assert_int_eq(lm ? 0 : -0x8000, r.ir[i]);
            }
            cester_assert_uint_eq(0x81f80000, r.flag);
        }
    }
)
