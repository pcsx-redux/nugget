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

// Dithered semi-transparent gouraud quads.
//
// The dither suite draws opaque primitives and the ABR matrix draws flat
// ones, so neither shows where dithering sits relative to the blend. Each
// test here uploads a 16x16 background whose three channels all vary
// across the block, then draws one shaded semi-transparent quad over it
// with dithering on (GP0(E1h) bit 9) and one of the four blend modes, and
// compares all 256 pixels against the table captured on silicon. Arms 0-3
// draw an untextured GP0(3Ah) quad, arms 4-7 a GP0(3Eh) quad textured
// from a 15-bit page whose texels all have bit 15 set, so every pixel
// blends.
//
// The quad's corners use unrelated colours so every channel sweeps a
// range with all low bits in play. The quad sits on a 4-aligned origin,
// so the dither matrix cell of a pixel is (x & 3, y & 3) in block-local
// coordinates too.
//
// The table is keyed on the GPU version read from GP1(10h) index 7, which
// answers 2 on the v2 GPU and leaves GPUREAD untouched on v0. Every row is
// printed as an OBS line, so a farm run re-captures the table.

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#include "common/hardware/dma.h"
#include "common/hardware/gpu.h"
#include "common/hardware/hwregs.h"
#include "common/hardware/irq.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

#include "raster-helpers.h"
#include "raster-expected-dither-semi.h"

CESTER_BODY(
static int s_interruptsWereEnabled;
static int s_isV2;
static uint16_t s_row[DS_SIZE];

static inline uint32_t dsRgb(uint8_t r, uint8_t g, uint8_t b) {
    return (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16);
}

// Background pixel at block-local (lx, ly). Mask bit clear.
static inline uint16_t dsBackground(int lx, int ly) {
    uint8_t r5 = (uint8_t)((lx * 2 + ly) & 31);
    uint8_t g5 = (uint8_t)((lx + ly * 2 + 5) & 31);
    uint8_t b5 = (uint8_t)((31 - lx - ly) & 31);
    return rasterVram555(r5, g5, b5);
}

// Texel at (u, v) of the 15-bit page, semi-transparency bit set.
static inline uint16_t dsTexel(int u, int v) {
    uint8_t r5 = (uint8_t)((u * 3 + v) & 31);
    uint8_t g5 = (uint8_t)((v * 2 + 7) & 31);
    uint8_t b5 = (uint8_t)((u + v * 3) & 31);
    return (uint16_t)(rasterVram555(r5, g5, b5) | 0x8000u);
}

static void dsUploadTexture(void) {
    waitGPU();
    GPU_DATA = 0xa0000000u;
    GPU_DATA = ((uint32_t)DS_TEX_Y << 16) | (uint32_t)DS_TEX_X;
    GPU_DATA = ((uint32_t)DS_TEX_SIZE << 16) | (uint32_t)DS_TEX_SIZE;
    int idx = 0;
    for (int v = 0; v < DS_TEX_SIZE; v++) {
        for (int u = 0; u < DS_TEX_SIZE; u += 2) {
            rasterStreamPace(idx++);
            GPU_DATA = (uint32_t)dsTexel(u, v) | ((uint32_t)dsTexel(u + 1, v) << 16);
        }
    }
}

static void dsUploadBackground(int16_t x0, int16_t y0) {
    waitGPU();
    GPU_DATA = 0xa0000000u;
    GPU_DATA = ((uint32_t)(uint16_t)y0 << 16) | (uint32_t)(uint16_t)x0;
    GPU_DATA = ((uint32_t)DS_SIZE << 16) | (uint32_t)DS_SIZE;
    int idx = 0;
    for (int ly = 0; ly < DS_SIZE; ly++) {
        for (int lx = 0; lx < DS_SIZE; lx += 2) {
            rasterStreamPace(idx++);
            GPU_DATA = (uint32_t)dsBackground(lx, ly) | ((uint32_t)dsBackground(lx + 1, ly) << 16);
        }
    }
}

// GP0(3Ah): shaded four-point polygon, semi-transparent.
static void dsShadedQuadSemi(int16_t x0, int16_t y0) {
    int16_t x1 = (int16_t)(x0 + DS_SIZE);
    int16_t y1 = (int16_t)(y0 + DS_SIZE);
    waitGPU();
    GPU_DATA = 0x3a000000u | dsRgb(255, 0, 128);
    GPU_DATA = ((uint32_t)(uint16_t)y0 << 16) | (uint32_t)(uint16_t)x0;
    GPU_DATA = dsRgb(0, 255, 37);
    GPU_DATA = ((uint32_t)(uint16_t)y0 << 16) | (uint32_t)(uint16_t)x1;
    GPU_DATA = dsRgb(16, 99, 255);
    GPU_DATA = ((uint32_t)(uint16_t)y1 << 16) | (uint32_t)(uint16_t)x0;
    GPU_DATA = dsRgb(200, 200, 3);
    GPU_DATA = ((uint32_t)(uint16_t)y1 << 16) | (uint32_t)(uint16_t)x1;
}

// GP0(3Eh): shaded textured four-point polygon, semi-transparent. UVs
// span the 16x16 texel block at the page origin.
static void dsShadedTexturedQuadSemi(int16_t x0, int16_t y0, uint32_t tpage) {
    int16_t x1 = (int16_t)(x0 + DS_SIZE);
    int16_t y1 = (int16_t)(y0 + DS_SIZE);
    waitGPU();
    GPU_DATA = 0x3e000000u | dsRgb(255, 0, 128);
    GPU_DATA = ((uint32_t)(uint16_t)y0 << 16) | (uint32_t)(uint16_t)x0;
    GPU_DATA = 0x0000u;
    GPU_DATA = dsRgb(0, 255, 37);
    GPU_DATA = ((uint32_t)(uint16_t)y0 << 16) | (uint32_t)(uint16_t)x1;
    GPU_DATA = (tpage << 16) | DS_SIZE;
    GPU_DATA = dsRgb(16, 99, 255);
    GPU_DATA = ((uint32_t)(uint16_t)y1 << 16) | (uint32_t)(uint16_t)x0;
    GPU_DATA = (uint32_t)DS_SIZE << 8;
    GPU_DATA = dsRgb(200, 200, 3);
    GPU_DATA = ((uint32_t)(uint16_t)y1 << 16) | (uint32_t)(uint16_t)x1;
    GPU_DATA = ((uint32_t)DS_SIZE << 8) | DS_SIZE;
}

// arm 0-3: untextured, ABR = arm. arm 4-7: textured, ABR = arm - 4.
static int dsRun(int arm) {
    int abr = arm & 3;
    int textured = arm >= 4;
    int16_t x0 = (int16_t)(DS_ORIGIN_X + abr * 32);
    int16_t y0 = (int16_t)(DS_ORIGIN_Y + textured * 32);
    const uint16_t* expect = s_isV2 ? DS_EXPECT_V2[arm] : DS_EXPECT_V0[arm];
    // Texpage: page X = DS_TEX_X / 64, Y = 0, ABR, 15-bit texels.
    uint32_t tpage = (uint32_t)(DS_TEX_X / 64) | ((uint32_t)abr << 5) | (2u << 7);

    rasterReset();
    dsUploadBackground(x0, y0);
    // E1: draw to display area, dither on, texpage fields as the quad's.
    sendGPUData(0xe1000600u | tpage);
    if (textured) {
        dsShadedTexturedQuadSemi(x0, y0, tpage);
    } else {
        dsShadedQuadSemi(x0, y0);
    }
    rasterFlushPrimitive();
    sendGPUData(0xe1000400u);

    int mismatches = 0;
    for (int ly = 0; ly < DS_SIZE; ly++) {
        rasterReadStrip(x0, (int16_t)(y0 + ly), DS_SIZE, s_row);
        ramsyscall_printf("OBS arm=%d y=%2d", arm, ly);
        for (int lx = 0; lx < DS_SIZE; lx++) ramsyscall_printf(" %04x", (unsigned)s_row[lx]);
        ramsyscall_printf("\n");
        for (int lx = 0; lx < DS_SIZE; lx++) {
            uint16_t want = expect[ly * DS_SIZE + lx];
            if (s_row[lx] != want) {
                if (mismatches < 8) {
                    ramsyscall_printf("MISMATCH arm=%d x=%d y=%d got=%04x want=%04x bg=%04x\n", arm, lx, ly,
                                      (unsigned)s_row[lx], (unsigned)want, (unsigned)dsBackground(lx, ly));
                }
                mismatches++;
            }
        }
    }
    ramsyscall_printf("RESULT arm=%d mismatches=%d of %d (%s table)\n", arm, mismatches, DS_SIZE * DS_SIZE,
                      s_isV2 ? "v2" : "v0");
    return mismatches;
}
)

CESTER_BEFORE_ALL(gpu_raster_dither_semi,
    s_interruptsWereEnabled = enterCriticalSection();
    IMASK = 0;
    IREG = 0;
    rasterFullReset();
    dsUploadTexture();

    // Seed GPUREAD with index 4 so an unanswered index 7 is visible.
    GPU_STATUS = 0x10000004;
    uint32_t seed = GPU_DATA;
    GPU_STATUS = 0x10000007;
    uint32_t idx7 = GPU_DATA;
    s_isV2 = idx7 == 2;

    ramsyscall_printf("\n=== gpu-raster-dither-semi: dithered semi-transparent gouraud quads ===\n");
    ramsyscall_printf("gpu-version idx7=%08x seed=%08x -> %s\n", (unsigned)idx7, (unsigned)seed,
                      s_isV2 ? "v2" : "v0");
    ramsyscall_printf("Grep '^OBS' to capture hardware-truth values.\n\n");
)

CESTER_AFTER_ALL(gpu_raster_dither_semi,
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

DS_TEST_0(ds_abr0_half, gpu_raster_dither_semi, int mismatches = dsRun(0); cester_assert_int_eq(0, mismatches); )
DS_TEST_1(ds_abr1_add, gpu_raster_dither_semi, int mismatches = dsRun(1); cester_assert_int_eq(0, mismatches); )
DS_TEST_2(ds_abr2_sub, gpu_raster_dither_semi, int mismatches = dsRun(2); cester_assert_int_eq(0, mismatches); )
DS_TEST_3(ds_abr3_quarter, gpu_raster_dither_semi, int mismatches = dsRun(3); cester_assert_int_eq(0, mismatches); )
DS_TEST_4(ds_tex_abr0_half, gpu_raster_dither_semi, int mismatches = dsRun(4); cester_assert_int_eq(0, mismatches); )
DS_TEST_5(ds_tex_abr1_add, gpu_raster_dither_semi, int mismatches = dsRun(5); cester_assert_int_eq(0, mismatches); )
DS_TEST_6(ds_tex_abr2_sub, gpu_raster_dither_semi, int mismatches = dsRun(6); cester_assert_int_eq(0, mismatches); )
DS_TEST_7(ds_tex_abr3_quarter, gpu_raster_dither_semi, int mismatches = dsRun(7); cester_assert_int_eq(0, mismatches); )
