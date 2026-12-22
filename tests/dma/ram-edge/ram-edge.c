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

// Where the words of a DMA go when the transfer runs past the end of RAM, and
// what a zero in BCR means. RAM_SIZE stays at the BIOS value (8MB window).
//
// On an SCPH-1000, 1001, 5501 and 7001:
//   - The 2MB end is not an edge. DMA2 and DMA4 carry on into the mirror at
//     200000h, both ways: the word after 1FFFFCh is the one at 000000h. MADR
//     ends at 200060h, DICR bit 15 stays clear.
//   - The 8MB end is one. The first word at 800000h stops the channel: CHCR
//     bit 24 clears, DICR bit 15 (and 31) is set, and nothing is moved for that
//     word or the ones after it. The words before it, earlier in the same
//     block included, are moved. MADR and BCR stay at the start of the block
//     that failed.
//   - DMA6 going down through 0 does the same at FFFFFCh: the links at 8, 4 and
//     0 are written (0 holds FFFFFCh), then the channel stops with DICR bit 15,
//     and no FFFFFFh terminator is written.
//   - Zero is 10000h: DMA6 BC, DMA2 sync-1 block count and DMA2 sync-1 block
//     size. With the block size at 0, RAM gets 10000h words, but only the first
//     46 to 76 of them (it varies) were the picture in order.

#include <stdint.h>

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#include "common/hardware/dma.h"
#include "common/hardware/hwregs.h"
#include "common/syscalls/syscalls.h"
#include "gpu-dma-harness.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(

#define RAM(a) (*(volatile uint32_t *)(0xa0000000u + (uint32_t)(a)))
#define PHYS(p) ((uint32_t)(uintptr_t)(p) & 0x1fffffff)
#define REG32(a) (*(volatile uint32_t *)(a))
#define LOW_WORDS 1024
#define TOP 0x1fff80u
#define TOP_WORDS 32
#define EDGE 0x1fffe0u
#define SENTINEL 0x5e5e5e5eu
#define MAX_HITS 256
#define RAM_MASK 0x1fffffu
#define BIG_WORDS 0x20000

// Word k of the pattern an arm moves. The tag keeps leftovers of one arm out
// of the next one's search.
#define PAT(tag, k) (0xda700000u | ((uint32_t)(tag) << 12) | (uint32_t)(k))

static uint32_t s_low[LOW_WORDS];
static uint32_t s_top[TOP_WORDS];
static uint32_t s_seenLow[32];
static uint32_t s_seenMirror[32];
static uint32_t s_seenTop[TOP_WORDS];
static uint32_t s_out[64] __attribute__((aligned(4)));
static uint32_t s_big[BIG_WORDS] __attribute__((aligned(4)));
static uint32_t s_oldAddr[MAX_HITS], s_newAddr[MAX_HITS];
static int s_old, s_new, s_good, s_rest, s_lowChanged;
static uint32_t s_madr, s_bcr, s_chcr, s_dicr, s_istat;
static int s_finished;

// Low RAM holds the exception vectors and kernel data. Between saveRam and
// restoreRam nothing may call the kernel, printf included.
static void saveRam(void) {
    for (int i = 0; i < LOW_WORDS; i++) s_low[i] = RAM(4 * i);
    for (int i = 0; i < TOP_WORDS; i++) s_top[i] = RAM(TOP + 4 * i);
    for (int i = 0; i < TOP_WORDS; i++) RAM(TOP + 4 * i) = SENTINEL;
}

static void restoreRam(void) {
    for (int i = 0; i < LOW_WORDS; i++) RAM(4 * i) = s_low[i];
    for (int i = 0; i < TOP_WORDS; i++) RAM(TOP + 4 * i) = s_top[i];
}

// Addresses in the 2MB whose word is in the range. Only addresses are stored,
// so the lists do not find themselves. Power-on RAM can match by chance:
// search once before the transfer, and only what appears after it counts.
static int searchInto(uint32_t *list, uint32_t first, uint32_t count) {
    int n = 0;
    for (uint32_t a = 0; a < 0x200000; a += 4) {
        if (RAM(a) - first >= count) continue;
        if (n < MAX_HITS) list[n] = a;
        n++;
    }
    return n;
}
static void searchBefore(uint32_t first, uint32_t count) { s_old = searchInto(s_oldAddr, first, count); }
static void searchAfter(uint32_t first, uint32_t count) {
    int n = searchInto(s_newAddr, first, count);
    s_new = 0;
    for (int i = 0; i < n && i < MAX_HITS; i++) {
        int k = 0;
        while (k < s_old && k < MAX_HITS && s_oldAddr[k] != s_newAddr[i]) k++;
        if (k == s_old || k == MAX_HITS) s_newAddr[s_new++] = s_newAddr[i];
    }
}

// Leading words of the pattern found from madr up, 2MB mirrors folded.
static void countGood(uint32_t madr, int tag) {
    s_good = 0;
    while (s_good < 32 && RAM((madr + 4 * s_good) & RAM_MASK) == PAT(tag, s_good)) s_good++;
}

static void observe(void) {
    s_lowChanged = 0;
    for (int i = 0; i < LOW_WORDS; i++) s_lowChanged += RAM(4 * i) != s_low[i];
    for (int i = 0; i < 32; i++) s_seenLow[i] = RAM(4 * i);
    for (int i = 0; i < 32; i++) s_seenMirror[i] = RAM(0x200000 + 4 * i);
    for (int i = 0; i < TOP_WORDS; i++) s_seenTop[i] = RAM(TOP + 4 * i);
}

static void clearDicr(void) {
    DICR = 0x7f000000;
    IREG = ~8;
}

static void run(int ch, uint32_t madr, uint32_t bcr, uint32_t chcr) {
    clearDicr();
    DMA_CTRL[ch].MADR = madr;
    DMA_CTRL[ch].BCR = bcr;
    DMA_CTRL[ch].CHCR = chcr;
    int i = 0;
    while (i < LIMIT && (DMA_CTRL[ch].CHCR & 0x01000000)) i++;
    s_finished = i < LIMIT;
    s_madr = DMA_CTRL[ch].MADR;
    s_bcr = DMA_CTRL[ch].BCR;
    s_chcr = DMA_CTRL[ch].CHCR;
    s_dicr = DICR;
    s_istat = IREG;
    if (!s_finished) DMA_CTRL[ch].CHCR = 0;
    clearDicr();
}

static void dump(const char *name, const char *what, const uint32_t *p, int n) {
    ramsyscall_printf("%s %s", name, what);
    for (int i = 0; i < n; i++) ramsyscall_printf(" %08x", p[i]);
    ramsyscall_printf("\n");
}

static void printRegs(const char *name) {
    ramsyscall_printf("OBS %s %s MADR %08x BCR %08x CHCR %08x DICR %08x ISTAT %08x\n", name,
                      s_finished ? "done" : "stuck", s_madr, s_bcr, s_chcr, s_dicr, s_istat);
}

static void printRam(const char *name) {
    printRegs(name);
    dump(name, "top 1fff80:", s_seenTop, TOP_WORDS);
    dump(name, "low 000000:", s_seenLow, 32);
    dump(name, "was 000000:", s_low, 32);
    dump(name, "mir 200000:", s_seenMirror, 32);
    ramsyscall_printf("OBS %s changed in 0..fff: %d, before %d, new in 2MB: %d at", name, s_lowChanged, s_old, s_new);
    for (int i = 0; i < s_new; i++) ramsyscall_printf(" %06x", s_newAddr[i]);
    ramsyscall_printf("\n");
}

// 32 words through a 16x4 rectangle.
static void gpuRect(uint32_t cmd, int w, int h) {
    waitIdle();
    GP0 = cmd;
    GP0 = xy(w == 1024 ? 0 : RX, w == 1024 ? 0 : RY);
    GP0 = xy(w, h);
}

static void vramWrite(uint32_t base, int w, int h) {
    gpuSetup();
    gpuRect(0xa0000000, w, h);
    for (int k = 0; k < w * h / 2; k++) {
        int p = 0;
        while (p < LIMIT && !(GP1 & 0x10000000)) p++;
        GP0 = base + k;
    }
    waitIdle();
}

static void vramRead(uint32_t *out, int n) {
    GP1 = 0x00000000;
    GP1 = 0x01000000;
    GP1 = 0x04000000;
    gpuRect(0xc0000000, 16, 4);
    int i = 0;
    while (i < LIMIT && !(GP1 & 0x08000000)) i++;
    for (i = 0; i < n; i++) out[i] = GP0;
}

static void gpuToRam(uint32_t madr, uint32_t bcr, int w, int h) {
    GP1 = 0x04000000;
    gpuRect(0xc0000000, w, h);
    int i = 0;
    while (i < LIMIT && !(GP1 & 0x08000000)) i++;
    GP1 = 0x04000003;
    run(DMA_GPU, madr, bcr, 0x01000200);
    GP1 = 0x04000000;
    GP1 = 0x00000000;
}

static void vramToRam(uint32_t madr, int tag, const char *name) {
    ramsyscall_printf("STEP %s MADR %06x\n", name, madr);
    vramWrite(PAT(tag, 0), 16, 4);
    saveRam();
    searchBefore(PAT(tag, 0), 32);
    gpuToRam(madr, (4 << 16) | 8, 16, 4);
    searchAfter(PAT(tag, 0), 32);
    countGood(madr, tag);
    observe();
    restoreRam();
    printRam(name);
}

static void putSource(uint32_t madr, int tag) {
    for (int k = 0; k < 32; k++) RAM((madr + 4 * k) & RAM_MASK) = PAT(tag, k);
}

// s_good = leading words of the pattern in s_out, s_rest = words after them
// that hold base, base + step, ...
static void checkOut(int tag, uint32_t base, uint32_t step) {
    s_good = s_rest = 0;
    while (s_good < 32 && s_out[s_good] == PAT(tag, s_good)) s_good++;
    for (int k = s_good; k < 32; k++) s_rest += s_out[k] == base + (k - s_good) * step;
}

static void ramToVram(uint32_t madr, int tag, const char *name) {
    ramsyscall_printf("STEP %s MADR %06x\n", name, madr);
    vramWrite(SENTINEL, 16, 4);
    saveRam();
    putSource(madr, tag);
    GP1 = 0x04000000;
    gpuRect(0xa0000000, 16, 4);
    GP1 = 0x04000002;
    run(DMA_GPU, madr, (4 << 16) | 8, 0x01000201);
    restoreRam();
    // Whatever the DMA did not send, the CPU does: the GPU holds an incomplete
    // row back. Past the rectangle these are GP0(00h).
    cpuFeed(32);
    waitIdle();
    vramRead(s_out, 32);
    checkOut(tag, 0xc000, 0x10001);
    printRegs(name);
    dump(name, "vram:", s_out, 32);
}

#define SPUCNT (*(volatile uint16_t *)0x1f801daa)
#define SPUSTAT (*(volatile uint16_t *)0x1f801dae)
#define SPU_ADDR (*(volatile uint16_t *)0x1f801da6)
#define SPU_TCTRL (*(volatile uint16_t *)0x1f801dac)
#define SPU_BASE 0x10000u
#define SPU_DELAY REG32(0x1f801014)
static void spuMode(unsigned mode) {
    SPUCNT = (SPUCNT & ~0x0030u) | (mode << 4);
    int n = 0;
    while ((SPUSTAT & 0x0030u) != (mode << 4) && n < 100000) n++;
}
// Reads need the slower DEV4 DMA timing. Uploads send 16 words more than the
// 32 that are checked, as the last few do not reach SPU RAM once the transfer
// mode goes back to stop.
static void spuDma(int toSpu, uint32_t madr) {
    spuMode(0);
    SPU_ADDR = SPU_BASE >> 3;
    SPU_DELAY = (SPU_DELAY & 0xf0ffffff) | (toSpu ? 0x20000000 : 0x22000000);
    spuMode(toSpu ? 2 : 3);
    run(DMA_SPU, madr, ((toSpu ? 12 : 8) << 16) | 4, toSpu ? 0x01000201 : 0x01000200);
    int n = 0;
    while ((SPUSTAT & 0x0400u) && n < 100000) n++;
    spuMode(0);
}
// s_big[0..31] goes to SPU RAM, then is wiped so a search cannot find it.
static void spuLoad(uint32_t base, int step) {
    SPUCNT = 0xc000;
    SPU_TCTRL = 0x0004;
    for (int k = 0; k < 32; k++) s_big[k] = base + k * step;
    spuDma(1, PHYS(s_big));
    for (int k = 0; k < 32; k++) s_big[k] = SENTINEL;
}

static void spuToRam(uint32_t madr, int tag, const char *name) {
    ramsyscall_printf("STEP %s MADR %06x\n", name, madr);
    spuLoad(PAT(tag, 0), 1);
    saveRam();
    searchBefore(PAT(tag, 0), 32);
    spuDma(0, madr);
    searchAfter(PAT(tag, 0), 32);
    countGood(madr, tag);
    observe();
    restoreRam();
    printRam(name);
}

static void ramToSpu(uint32_t madr, int tag, const char *name) {
    ramsyscall_printf("STEP %s MADR %06x\n", name, madr);
    spuLoad(SENTINEL, 0);
    saveRam();
    putSource(madr, tag);
    spuDma(1, madr);
    restoreRam();
    printRegs(name);
    uint32_t madrEnd = s_madr, bcrEnd = s_bcr, dicrEnd = s_dicr;
    int finished = s_finished;
    for (int k = 0; k < 64; k++) s_out[k] = 0;
    spuDma(0, PHYS(s_out));
    dump(name, "spu:", s_out, 32);
    checkOut(tag, SENTINEL, 0);
    s_madr = madrEnd;
    s_bcr = bcrEnd;
    s_dicr = dicrEnd;
    s_finished = finished;
}

static void otcEdge(void) {
    ramsyscall_printf("STEP otc_edge MADR 000008\n");
    saveRam();
    searchBefore(0x00ffffe0u, 32);
    run(DMA_GPUOTC, 8, 8, 0x11000002);
    searchAfter(0x00ffffe0u, 32);
    observe();
    restoreRam();
    printRam("otc_edge");
}

// Extent of what a transfer wrote into s_big.
static int s_first, s_last, s_written;
static void bigFill(void) { for (int i = 0; i < BIG_WORDS; i++) s_big[i] = SENTINEL; }
static void bigReport(const char *name) {
    volatile uint32_t *b = &RAM(PHYS(s_big));
    s_first = s_last = -1;
    s_written = 0;
    for (int i = 0; i < BIG_WORDS; i++) {
        if (b[i] == SENTINEL) continue;
        if (s_first < 0) s_first = i;
        s_last = i;
        s_written++;
    }
    printRegs(name);
    ramsyscall_printf("OBS %s buffer %06x written %d first +%05x last +%05x\n", name, PHYS(s_big), s_written,
                      4 * s_first, 4 * s_last);
    if (s_first < 0) return;
    int n = s_last - s_first + 1;
    if (n > 24) n = 24;
    for (int i = 0; i < n; i++) s_out[i] = b[s_first + i];
    dump(name, "first:", s_out, n);
    for (int i = 0; i < n; i++) s_out[i] = b[s_last - n + 1 + i];
    dump(name, "last:", s_out, n);
}

static int s_bad, s_matching, s_firstBad;
static void otcCount(uint32_t bcr, const char *name) {
    uint32_t madr = PHYS(&s_big[BIG_WORDS - 1]);
    ramsyscall_printf("STEP %s MADR %06x BCR %08x\n", name, madr, bcr);
    bigFill();
    run(DMA_GPUOTC, madr, bcr, 0x11000002);
    bigReport(name);
    s_bad = 0;
    if (s_first >= 0)
        for (int i = s_first; i <= s_last; i++)
            s_bad += RAM(PHYS(&s_big[i])) != (i == s_first ? 0xffffffu : PHYS(&s_big[i - 1]));
    ramsyscall_printf("OBS %s bad links %d\n", name, s_bad);
}

// 128K numbered words in VRAM, moved to s_big with a zero in BCR.
static void gpuCount(uint32_t bcr, const char *name) {
    ramsyscall_printf("STEP %s MADR %06x BCR %08x\n", name, PHYS(s_big), bcr);
    vramWrite(0xb0000000u, 1024, 256);
    bigFill();
    gpuToRam(PHYS(s_big), bcr, 1024, 256);
    bigReport(name);
    s_matching = 0;
    s_firstBad = -1;
    for (int i = 0; i <= s_last; i++) {
        if (RAM(PHYS(&s_big[i])) == 0xb0000000u + i) s_matching++;
        else if (s_firstBad < 0) s_firstBad = i;
    }
    ramsyscall_printf("OBS %s in order %d first out of order %d\n", name, s_matching, s_firstBad);
    if (s_firstBad >= 0) {
        for (int i = 0; i < 24; i++) s_out[i] = RAM(PHYS(&s_big[(s_firstBad + i) & (BIG_WORDS - 1)]));
        dump(name, "from there:", s_out, 24);
    }
}

static int s_interruptsWereEnabled;
static uint32_t s_dpcr, s_dicrWas, s_spuDelay;

)

CESTER_BEFORE_ALL(dma_ram_edge,
    s_interruptsWereEnabled = enterCriticalSection();
    s_dpcr = DPCR;
    s_dicrWas = DICR;
    s_spuDelay = SPU_DELAY;
    DPCR |= 0x08080800;
    uint32_t sp;
    __asm__ volatile("move %0, $sp" : "=r"(sp));
    ramsyscall_printf("OBS setup RAM_SIZE %08x DPCR %08x DICR %08x sp %08x buffer %06x\n", REG32(0x1f801060), DPCR,
                      s_dicrWas, sp, PHYS(s_big));
)

CESTER_AFTER_ALL(dma_ram_edge,
    clearDicr();
    DICR = s_dicrWas & 0x00ff003f;
    DPCR = s_dpcr;
    SPU_DELAY = s_spuDelay;
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

// Controls: the same transfers well inside RAM.
CESTER_TEST(gpu_from_control, dma_ram_edge,
    vramToRam(PHYS(s_big), 1, "gpu_from_control");
    cester_assert_int_eq(1, s_finished);
    cester_assert_uint_eq(0u, s_dicr);
    cester_assert_int_eq(32, s_good);
    cester_assert_int_eq(32, s_new);
)
CESTER_TEST(gpu_to_control, dma_ram_edge,
    ramToVram(PHYS(s_big), 2, "gpu_to_control");
    cester_assert_int_eq(1, s_finished);
    cester_assert_uint_eq(0u, s_dicr);
    cester_assert_int_eq(32, s_good);
)
CESTER_TEST(spu_from_control, dma_ram_edge,
    spuToRam(PHYS(s_big), 3, "spu_from_control");
    cester_assert_int_eq(1, s_finished);
    cester_assert_uint_eq(0u, s_dicr);
    cester_assert_int_eq(32, s_good);
    cester_assert_int_eq(32, s_new);
)
CESTER_TEST(spu_to_control, dma_ram_edge,
    ramToSpu(PHYS(s_big), 4, "spu_to_control");
    cester_assert_int_eq(1, s_finished);
    cester_assert_uint_eq(0u, s_dicr);
    cester_assert_int_eq(32, s_good);
)
CESTER_TEST(otc_control, dma_ram_edge,
    otcCount(8, "otc_control");
    cester_assert_int_eq(1, s_finished);
    cester_assert_uint_eq(0u, s_dicr);
    cester_assert_int_eq(8, s_written);
    cester_assert_int_eq(0, s_bad);
)
CESTER_TEST(gpu_count_control, dma_ram_edge,
    gpuCount((4 << 16) | 16, "gpu_count_control");
    cester_assert_int_eq(1, s_finished);
    cester_assert_uint_eq(0u, s_dicr);
    cester_assert_int_eq(64, s_written);
    cester_assert_int_eq(64, s_matching);
)
// Across the 2MB end: the next words are at address 0.
CESTER_MAYBE_TEST(gpu_from_edge, dma_ram_edge,
    vramToRam(EDGE, 5, "gpu_from_edge");
    cester_assert_int_eq(1, s_finished);
    cester_assert_uint_eq(0u, s_dicr);
    cester_assert_uint_eq(0x200060u, s_madr);
    cester_assert_int_eq(32, s_good);
    cester_assert_int_eq(32, s_new);
)
CESTER_MAYBE_TEST(gpu_to_edge, dma_ram_edge,
    ramToVram(EDGE, 6, "gpu_to_edge");
    cester_assert_int_eq(1, s_finished);
    cester_assert_uint_eq(0u, s_dicr);
    cester_assert_uint_eq(0x200060u, s_madr);
    cester_assert_int_eq(32, s_good);
)
CESTER_MAYBE_TEST(spu_from_edge, dma_ram_edge,
    spuToRam(EDGE, 7, "spu_from_edge");
    cester_assert_int_eq(1, s_finished);
    cester_assert_uint_eq(0u, s_dicr);
    cester_assert_uint_eq(0x200060u, s_madr);
    cester_assert_int_eq(32, s_good);
    cester_assert_int_eq(32, s_new);
)
CESTER_MAYBE_TEST(spu_to_edge, dma_ram_edge,
    ramToSpu(EDGE, 8, "spu_to_edge");
    cester_assert_int_eq(1, s_finished);
    cester_assert_uint_eq(0u, s_dicr);
    cester_assert_uint_eq(0x2000a0u, s_madr);
    cester_assert_int_eq(32, s_good);
)
// Zero in a BCR field.
CESTER_MAYBE_TEST(otc_zero, dma_ram_edge,
    otcCount(0, "otc_zero");
    cester_assert_int_eq(1, s_finished);
    cester_assert_uint_eq(0u, s_dicr);
    cester_assert_int_eq(65536, s_written);
    cester_assert_int_eq(65536, s_first);
    cester_assert_int_eq(0, s_bad);
)
CESTER_MAYBE_TEST(gpu_zero_blocks, dma_ram_edge,
    gpuCount(1, "gpu_zero_blocks");
    cester_assert_int_eq(1, s_finished);
    cester_assert_uint_eq(0u, s_dicr);
    cester_assert_uint_eq(PHYS(s_big) + 0x40000, s_madr);
    cester_assert_int_eq(65536, s_written);
    cester_assert_int_eq(65536, s_matching);
)
CESTER_MAYBE_TEST(gpu_zero_size, dma_ram_edge,
    gpuCount(1 << 16, "gpu_zero_size");
    cester_assert_int_eq(1, s_finished);
    cester_assert_uint_eq(0u, s_dicr);
    cester_assert_uint_eq(PHYS(s_big) + 0x40000, s_madr);
    cester_assert_int_eq(65536, s_written);
    cester_assert_int_eq(65535, s_last);
)
// Past the 8MB window, going down through 0 and going up through 800000h.
CESTER_MAYBE_TEST(otc_edge, dma_ram_edge,
    otcEdge();
    cester_assert_int_eq(1, s_finished);
    cester_assert_uint_eq(0x80008000u, s_dicr);
    cester_assert_uint_eq(4u, s_seenLow[2]);
    cester_assert_uint_eq(0u, s_seenLow[1]);
    cester_assert_uint_eq(0xfffffcu, s_seenLow[0]);
    cester_assert_uint_eq(SENTINEL, s_seenTop[TOP_WORDS - 1]);
    cester_assert_int_eq(1, s_new);
)
CESTER_MAYBE_TEST(gpu_to_window, dma_ram_edge,
    ramToVram(0x7fffe0, 9, "gpu_to_window");
    cester_assert_int_eq(1, s_finished);
    cester_assert_uint_eq(0x80008000u, s_dicr);
    cester_assert_uint_eq(0x800000u, s_madr);
    cester_assert_uint_eq(0x30008u, s_bcr);
    cester_assert_int_eq(8, s_good);
    cester_assert_int_eq(24, s_rest);
)
CESTER_MAYBE_TEST(gpu_from_window, dma_ram_edge,
    vramToRam(0x7fffe0, 10, "gpu_from_window");
    cester_assert_int_eq(1, s_finished);
    cester_assert_uint_eq(0x80008000u, s_dicr);
    cester_assert_uint_eq(0x800000u, s_madr);
    cester_assert_uint_eq(0x30008u, s_bcr);
    cester_assert_int_eq(8, s_good);
    cester_assert_int_eq(8, s_new);
    cester_assert_int_eq(0, s_lowChanged);
)
CESTER_MAYBE_TEST(spu_to_window, dma_ram_edge,
    ramToSpu(0x7fffe0, 11, "spu_to_window");
    cester_assert_int_eq(1, s_finished);
    cester_assert_uint_eq(0x80008000u, s_dicr);
    cester_assert_uint_eq(0x800000u, s_madr);
    cester_assert_uint_eq(0xa0004u, s_bcr);
    // The last of the 8 words can stay in the SPU, see spuDma.
    cester_assert_true(s_good == 7 || s_good == 8);
    cester_assert_int_eq(32, s_good + s_rest);
)
CESTER_MAYBE_TEST(spu_from_window, dma_ram_edge,
    spuToRam(0x7fffe0, 12, "spu_from_window");
    cester_assert_int_eq(1, s_finished);
    cester_assert_uint_eq(0x80008000u, s_dicr);
    cester_assert_uint_eq(0x800000u, s_madr);
    cester_assert_uint_eq(0x60004u, s_bcr);
    cester_assert_int_eq(8, s_good);
    cester_assert_int_eq(8, s_new);
    cester_assert_int_eq(0, s_lowChanged);
)
CESTER_MAYBE_TEST(gpu_to_window_mid, dma_ram_edge,
    ramToVram(0x7ffff0, 13, "gpu_to_window_mid");
    cester_assert_int_eq(1, s_finished);
    cester_assert_uint_eq(0x80008000u, s_dicr);
    cester_assert_uint_eq(0x7ffff0u, s_madr);
    cester_assert_uint_eq(0x40008u, s_bcr);
    cester_assert_int_eq(4, s_good);
    cester_assert_int_eq(28, s_rest);
)
CESTER_MAYBE_TEST(gpu_from_window_mid, dma_ram_edge,
    vramToRam(0x7ffff0, 14, "gpu_from_window_mid");
    cester_assert_int_eq(1, s_finished);
    cester_assert_uint_eq(0x80008000u, s_dicr);
    cester_assert_uint_eq(0x7ffff0u, s_madr);
    cester_assert_uint_eq(0x40008u, s_bcr);
    cester_assert_int_eq(4, s_good);
    cester_assert_int_eq(4, s_new);
    cester_assert_int_eq(0, s_lowChanged);
)
