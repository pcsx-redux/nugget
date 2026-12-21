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

/*
 * The texture page after a culled textured polygon. A textured polygon with
 * an edge over the size limit (dx > 1023 or dy > 511) draws nothing, but its
 * texpage still loads GPUSTAT bits 0-8 and becomes the page the next sprite
 * samples. A quad is culled per triangle: when only one of its two triangles
 * is over the limit, the other one draws, whatever the shading. Measured on
 * SCPH-1000, SCPH-1001, SCPH-5501 and SCPH-7001.
 *
 * Page A sits at VRAM x=512 and holds red texels, page B at x=768 holds
 * green; both are 15bpp. GP0(E1h) selects page A, a textured polygon carries
 * page B, then a sprite at (100,100) samples texel (0,0) of whichever page
 * the GPU holds. Readbacks: poly (302,302) lies in triangle (0,1,2) of every
 * quad and also in triangle (1,2,3) when v3 is far left, poly2 (313,313) in
 * triangle (1,2,3) when v3 is (316,316), poly3 (298,302) in triangle (1,2,3)
 * only when v3 is far left. Grep '^RESULT' for the raw observations.
 */

#include <stdint.h>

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

CESTER_BODY(
static int s_interruptsWereEnabled;

#define PAGE_A 0x108
#define PAGE_B 0x10c
#define E1_A (0x400 | PAGE_A)
#define RED RASTER_VRAM_RED
#define GREEN RASTER_VRAM_GREEN
#define NONE RASTER_SENTINEL

static uint32_t stat(void) {
    while ((GPU_STATUS & 0x14000000) != 0x14000000);
    return GPU_STATUS & 0x7ff;
}

static void prepare(void) {
    rasterReset();
    rasterFillRect(512, 0, 16, 16, RASTER_VRAM_RED);
    rasterFillRect(768, 0, 16, 16, RASTER_VRAM_GREEN);
    rasterClearTestRegion(96, 96, 32, 32);
    rasterClearTestRegion(296, 296, 32, 32);
    waitGPU();
    GPU_DATA = 0xe1000000 | E1_A;
}

static void sprite(void) {
    waitGPU();
    GPU_DATA = 0x65000000;
    GPU_DATA = (100 << 16) | 100;
    GPU_DATA = 0x00000000;
    GPU_DATA = (16 << 16) | 16;
    waitGPU();
}

static void texQuad(int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t x2, int16_t y2, int16_t x3, int16_t y3) {
    waitGPU();
    GPU_DATA = 0x2d808080;
    GPU_DATA = ((uint32_t)(uint16_t)y0 << 16) | (uint16_t)x0;
    GPU_DATA = 0x00000000;
    GPU_DATA = ((uint32_t)(uint16_t)y1 << 16) | (uint16_t)x1;
    GPU_DATA = ((uint32_t)PAGE_B << 16) | 0x000f;
    GPU_DATA = ((uint32_t)(uint16_t)y2 << 16) | (uint16_t)x2;
    GPU_DATA = 0x00000f00;
    GPU_DATA = ((uint32_t)(uint16_t)y3 << 16) | (uint16_t)x3;
    GPU_DATA = 0x00000f0f;
    waitGPU();
}

static void texTri(int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t x2, int16_t y2) {
    waitGPU();
    GPU_DATA = 0x25808080;
    GPU_DATA = ((uint32_t)(uint16_t)y0 << 16) | (uint16_t)x0;
    GPU_DATA = 0x00000000;
    GPU_DATA = ((uint32_t)(uint16_t)y1 << 16) | (uint16_t)x1;
    GPU_DATA = ((uint32_t)PAGE_B << 16) | 0x000f;
    GPU_DATA = ((uint32_t)(uint16_t)y2 << 16) | (uint16_t)x2;
    GPU_DATA = 0x00000f00;
    waitGPU();
}

/* Any polygon quad: the command byte says which colour and texture words follow. */
static void anyQuad(uint8_t cmd, const int16_t *xy) {
    static const uint32_t uv[4] = {0x00000000, ((uint32_t)PAGE_B << 16) | 0x000f, 0x00000f00, 0x00000f0f};
    uint32_t color = (cmd & 4) ? 0x808080 : RASTER_CMD_GREEN;
    waitGPU();
    for (unsigned i = 0; i < 4; i++) {
        if (i == 0) {
            GPU_DATA = ((uint32_t)cmd << 24) | color;
        } else if (cmd & 0x10) {
            GPU_DATA = color;
        }
        GPU_DATA = ((uint32_t)(uint16_t)xy[i * 2 + 1] << 16) | (uint16_t)xy[i * 2];
        if (cmd & 4) GPU_DATA = uv[i];
    }
    waitGPU();
}

static uint32_t s_after;
static uint16_t s_sprite, s_poly, s_poly2, s_poly3;

static void report(const char *arm, uint32_t before, uint32_t after) {
    uint16_t spr = rasterReadPixel(100, 100);
    uint16_t poly = rasterReadPixel(302, 302);
    uint16_t poly2 = rasterReadPixel(313, 313);
    uint16_t poly3 = rasterReadPixel(298, 302);
    s_after = after;
    s_sprite = spr;
    s_poly = poly;
    s_poly2 = poly2;
    s_poly3 = poly3;
    ramsyscall_printf("RESULT tpage-cull arm=%s stat_before=0x%03x stat_after=0x%03x sprite=0x%04x poly=0x%04x poly2=0x%04x poly3=0x%04x\n",
                      arm, (unsigned)before, (unsigned)after, (unsigned)spr, (unsigned)poly, (unsigned)poly2,
                      (unsigned)poly3);
}
)

CESTER_BEFORE_ALL(tpage_cull,
    s_interruptsWereEnabled = enterCriticalSection();
    IMASK = 0;
    IREG = 0;
    rasterFullReset();
    ramsyscall_printf("\n=== gpu-tpage-cull: red=0x%04x green=0x%04x sentinel=0x%04x ===\n",
                      (unsigned)RASTER_VRAM_RED, (unsigned)RASTER_VRAM_GREEN, (unsigned)RASTER_SENTINEL);
)

CESTER_AFTER_ALL(tpage_cull,
    GPU_STATUS = 0x00000000;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(e1Only, tpage_cull,
    prepare();
    uint32_t s0 = stat();
    sprite();
    report("e1-only", s0, stat());
    cester_assert_uint_eq(0x508, s_after);
    cester_assert_uint_eq(RED, s_sprite);
    cester_assert_uint_eq(NONE, s_poly);
    cester_assert_uint_eq(NONE, s_poly2);
    cester_assert_uint_eq(NONE, s_poly3);
)

CESTER_TEST(drawnQuad, tpage_cull,
    prepare();
    uint32_t s0 = stat();
    texQuad(300, 300, 316, 300, 300, 316, 316, 316);
    uint32_t s1 = stat();
    sprite();
    report("drawn-quad", s0, s1);
    cester_assert_uint_eq(0x50c, s_after);
    cester_assert_uint_eq(GREEN, s_sprite);
    cester_assert_uint_eq(GREEN, s_poly);
    cester_assert_uint_eq(GREEN, s_poly2);
    cester_assert_uint_eq(NONE, s_poly3);
)

CESTER_TEST(drawnTri, tpage_cull,
    prepare();
    uint32_t s0 = stat();
    texTri(300, 300, 316, 300, 300, 316);
    uint32_t s1 = stat();
    sprite();
    report("drawn-tri", s0, s1);
    cester_assert_uint_eq(0x50c, s_after);
    cester_assert_uint_eq(GREEN, s_sprite);
    cester_assert_uint_eq(GREEN, s_poly);
    cester_assert_uint_eq(NONE, s_poly2);
    cester_assert_uint_eq(NONE, s_poly3);
)

CESTER_TEST(culledQuadDx, tpage_cull,
    prepare();
    uint32_t s0 = stat();
    texQuad(-600, 300, 500, 300, -600, 316, 500, 316);
    uint32_t s1 = stat();
    sprite();
    report("culled-quad-dx", s0, s1);
    cester_assert_uint_eq(0x50c, s_after);
    cester_assert_uint_eq(GREEN, s_sprite);
    cester_assert_uint_eq(NONE, s_poly);
    cester_assert_uint_eq(NONE, s_poly2);
    cester_assert_uint_eq(NONE, s_poly3);
)

CESTER_TEST(culledTriDx, tpage_cull,
    prepare();
    uint32_t s0 = stat();
    texTri(-600, 300, 500, 300, -600, 316);
    uint32_t s1 = stat();
    sprite();
    report("culled-tri-dx", s0, s1);
    cester_assert_uint_eq(0x50c, s_after);
    cester_assert_uint_eq(GREEN, s_sprite);
    cester_assert_uint_eq(NONE, s_poly);
    cester_assert_uint_eq(NONE, s_poly2);
    cester_assert_uint_eq(NONE, s_poly3);
)

CESTER_TEST(culledTriDy, tpage_cull,
    prepare();
    uint32_t s0 = stat();
    texTri(300, -300, 316, 316, 300, 316);
    uint32_t s1 = stat();
    sprite();
    report("culled-tri-dy", s0, s1);
    cester_assert_uint_eq(0x50c, s_after);
    cester_assert_uint_eq(GREEN, s_sprite);
    cester_assert_uint_eq(NONE, s_poly);
    cester_assert_uint_eq(NONE, s_poly2);
    cester_assert_uint_eq(NONE, s_poly3);
)

CESTER_TEST(halfCulledQuad, tpage_cull,
    prepare();
    uint32_t s0 = stat();
    texQuad(300, 300, 316, 300, 300, 316, -724, 316);
    uint32_t s1 = stat();
    sprite();
    report("half-culled-quad", s0, s1);
    cester_assert_uint_eq(0x50c, s_after);
    cester_assert_uint_eq(GREEN, s_sprite);
    cester_assert_uint_eq(GREEN, s_poly);
    cester_assert_uint_eq(NONE, s_poly2);
    cester_assert_uint_eq(NONE, s_poly3);
)

CESTER_TEST(culledThenFlat, tpage_cull,
    prepare();
    uint32_t s0 = stat();
    texTri(-600, 300, 500, 300, -600, 316);
    rasterFlatTri(RASTER_CMD_WHITE, 300, 300, 316, 300, 300, 316);
    waitGPU();
    uint32_t s1 = stat();
    sprite();
    report("culled-then-flat", s0, s1);
    cester_assert_uint_eq(0x50c, s_after);
    cester_assert_uint_eq(GREEN, s_sprite);
    cester_assert_uint_eq(RASTER_VRAM_WHITE, s_poly);
    cester_assert_uint_eq(NONE, s_poly2);
    cester_assert_uint_eq(NONE, s_poly3);
)

CESTER_TEST(halfCulledQuadFirst, tpage_cull,
    prepare();
    uint32_t s0 = stat();
    texQuad(-724, 300, 316, 300, 300, 316, 316, 316);
    uint32_t s1 = stat();
    sprite();
    report("half-culled-quad-first", s0, s1);
    cester_assert_uint_eq(0x50c, s_after);
    cester_assert_uint_eq(GREEN, s_sprite);
    cester_assert_uint_eq(NONE, s_poly);
    cester_assert_uint_eq(GREEN, s_poly2);
    cester_assert_uint_eq(NONE, s_poly3);
)

CESTER_TEST(halfCulledFlat, tpage_cull,
    static const int16_t second[8] = {300, 300, 316, 300, 300, 316, -724, 316};
    static const int16_t first[8] = {-724, 300, 316, 300, 300, 316, 316, 316};
    prepare();
    uint32_t s0 = stat();
    anyQuad(0x28, second);
    report("half-culled-flat", s0, stat());
    cester_assert_uint_eq(GREEN, s_poly);
    cester_assert_uint_eq(NONE, s_poly2);
    cester_assert_uint_eq(NONE, s_poly3);
    prepare();
    s0 = stat();
    anyQuad(0x28, first);
    report("half-culled-flat-first", s0, stat());
    cester_assert_uint_eq(NONE, s_poly);
    cester_assert_uint_eq(GREEN, s_poly2);
    cester_assert_uint_eq(NONE, s_poly3);
)

CESTER_TEST(halfCulledGouraud, tpage_cull,
    static const int16_t second[8] = {300, 300, 316, 300, 300, 316, -724, 316};
    static const int16_t first[8] = {-724, 300, 316, 300, 300, 316, 316, 316};
    prepare();
    uint32_t s0 = stat();
    anyQuad(0x38, second);
    report("half-culled-gouraud", s0, stat());
    cester_assert_uint_eq(GREEN, s_poly);
    cester_assert_uint_eq(NONE, s_poly2);
    cester_assert_uint_eq(NONE, s_poly3);
    prepare();
    s0 = stat();
    anyQuad(0x38, first);
    report("half-culled-gouraud-first", s0, stat());
    cester_assert_uint_eq(NONE, s_poly);
    cester_assert_uint_eq(GREEN, s_poly2);
    cester_assert_uint_eq(NONE, s_poly3);
)

CESTER_TEST(halfCulledModulated, tpage_cull,
    static const int16_t second[8] = {300, 300, 316, 300, 300, 316, -724, 316};
    static const int16_t first[8] = {-724, 300, 316, 300, 300, 316, 316, 316};
    prepare();
    uint32_t s0 = stat();
    anyQuad(0x2c, second);
    report("half-culled-modulated", s0, stat());
    cester_assert_uint_eq(GREEN, s_poly);
    cester_assert_uint_eq(NONE, s_poly2);
    cester_assert_uint_eq(NONE, s_poly3);
    prepare();
    s0 = stat();
    anyQuad(0x2c, first);
    report("half-culled-modulated-first", s0, stat());
    cester_assert_uint_eq(NONE, s_poly);
    cester_assert_uint_eq(GREEN, s_poly2);
    cester_assert_uint_eq(NONE, s_poly3);
)

CESTER_TEST(halfCulledGouraudTextured, tpage_cull,
    static const int16_t second[8] = {300, 300, 316, 300, 300, 316, -724, 316};
    static const int16_t first[8] = {-724, 300, 316, 300, 300, 316, 316, 316};
    prepare();
    uint32_t s0 = stat();
    anyQuad(0x3c, second);
    report("half-culled-gouraud-textured", s0, stat());
    cester_assert_uint_eq(GREEN, s_poly);
    cester_assert_uint_eq(NONE, s_poly2);
    cester_assert_uint_eq(NONE, s_poly3);
    prepare();
    s0 = stat();
    anyQuad(0x3c, first);
    report("half-culled-gouraud-textured-first", s0, stat());
    cester_assert_uint_eq(NONE, s_poly);
    cester_assert_uint_eq(GREEN, s_poly2);
    cester_assert_uint_eq(NONE, s_poly3);
)
