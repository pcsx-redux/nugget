/*
 * Where reverb work-area addresses land when an offset is negative or longer
 * than the work area.
 *
 * Every volume is 0, so the reverb formula reduces to copies:
 *   [mxSAME] = [mxSAME-2], [mxDIFF] = [mxDIFF-2],
 *   [mxAPF2] = [mxAPF1-dAPF1], [mxAPF1] = 0.
 * Sound RAM is filled with values that name their own address, the work area
 * is restarted (writing mBASE resets the buffer address), reverb writes run for
 * a fixed number of 22.05 kHz steps, and the RAM is dumped. A copied value says
 * where it was read from; a changed address says where it was written.
 *
 * Fill: 7D000h and up hold 4000h + (a - 7D000h) / 2; below that
 * C000h + ((a / 2) AND 3FFFh). 01000h..0103Fh holds a silent looping block that
 * every voice plays at volume 0, so no voice address wanders over the IRQ
 * address; that range and the capture buffers below it are not compared.
 *
 * Output lines start with "RW29":
 *   ARM name esa steps     start of a copy arm
 *   D addr v0 v1 ...       changed halfwords from addr, up to 16 per line
 *   S name below inside    changed halfword counts below and inside the area
 *   I name unit pre n t..  IRQ arm: IRQ address unit, flag before the restart,
 *                          number of bursts, first burst start times in
 *                          sysclk/8 ticks after the mBASE write (192 per step)
 *   Z name when 7ff80: ...  7FF80h..7FFFFh readback for the zero-fill arms
 * The address and rule analysis is done off-line.
 */

#include <stdint.h>

#include "common/hardware/counters.h"
#include "common/hardware/dma.h"
#include "common/hardware/hwregs.h"
#include "common/hardware/pcsxhw.h"
#include "common/hardware/spu.h"
#include "common/syscalls/syscalls.h"

#include "../spu-dma-write.h"

#define SILENT_ADDR 0x1000u
#define FILL_START 0x1040u
#define RAM_END 0x80000u
#define CHUNK 0x8000u
#define SLACK 0x100u
#define TICKS_PER_STEP 192u
#define MAX_PRINT 3000u
#define MAX_BURSTS 8

enum Kind { COPY, IRQ, ZERO };

struct Ovr {
    uint8_t reg;
    uint16_t value;
};

struct Arm {
    const char *name;
    enum Kind kind;
    uint16_t esa;
    uint16_t steps;
    uint32_t irqUnit;
    const uint16_t *full; /* replaces the defaults entirely when set */
    struct Ovr ovr[4];
    uint8_t blockFill; /* below-area fill names the 32 KiB block: C000h + (a >> 15) */
};

/* Register indices into SPU_REVERB as an array of halfwords. */
enum {
    R_DAPF1 = 0,
    R_MLSAME = 10,
    R_MRDIFF = 19,
    R_MLDIFF = 18,
    R_MLAPF1 = 26,
};

static const uint16_t kDefaults[32] = {
    0x0000, 0x0000,                                                 /* dAPF1, dAPF2 */
    0, 0, 0, 0, 0, 0, 0, 0,                                         /* volumes */
    0x0100, 0x0180,                                                 /* mLSAME, mRSAME */
    0x0001, 0x0001, 0x0001, 0x0001,                                 /* mxCOMB1, mxCOMB2 */
    0x0001, 0x0001,                                                 /* dLSAME, dRSAME */
    0x0080, 0x0500,                                                 /* mLDIFF, mRDIFF */
    0x0001, 0x0001, 0x0001, 0x0001,                                 /* mxCOMB3, mxCOMB4 */
    0x0001, 0x0001,                                                 /* dLDIFF, dRDIFF */
    0x0280, 0x0300, 0x0380, 0x0480,                                 /* mLAPF1, mRAPF1, mLAPF2, mRAPF2 */
    0, 0,                                                           /* vLIN, vRIN */
};

static const uint16_t kSpaceEcho[32] = {
    0x033D, 0x0231, 0x7E00, 0x5000, 0xB400, 0xB000, 0x4C00, 0xB000,
    0x6000, 0x5400, 0x1ED6, 0x1A31, 0x1D14, 0x183B, 0x1BC2, 0x16B2,
    0x1A32, 0x15EF, 0x15EE, 0x1055, 0x1334, 0x0F2D, 0x11F6, 0x0C5D,
    0x1056, 0x0AE1, 0x0AE0, 0x07A2, 0x0464, 0x0232, 0x8000, 0x8000,
};

static const uint16_t kAll0[32] = {0};
static const uint16_t kAll1[32] = {
    1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0,
};

#define T1 {{R_MLDIFF, 0x0000}}
#define T2 {{R_MLAPF1, 0x0000}, {R_DAPF1, 0x0040}}
#define B {R_MRDIFF, 0x0400}

static const struct Arm kArms[] = {
    {"C0", COPY, 0xFA00, 220, 0, 0, {{0xff, 0}}},
    {"T1", COPY, 0xFA00, 220, 0, 0, T1},
    {"T2", COPY, 0xFA00, 220, 0, 0, T2},
    {"T3", COPY, 0xFA00, 220, 0, 0, {{R_MLSAME, 0x1000}}},
    {"T4", COPY, 0xFA00, 220, 0, 0, {{R_MLSAME, 0x1A31}}},
    {"C0b", COPY, 0xFB00, 220, 0, 0, {B}},
    {"T1b", COPY, 0xFB00, 220, 0, 0, {B, {R_MLDIFF, 0x0000}}},
    {"T2b", COPY, 0xFB00, 220, 0, 0, {B, {R_MLAPF1, 0x0000}, {R_DAPF1, 0x0040}}},
    {"T5", COPY, 0xFFFE, 2205, 0, kSpaceEcho, {{0xff, 0}}},
    {"T1k", COPY, 0xFA00, 220, 0, 0, T1, 1},
    {"T2k", COPY, 0xFA00, 220, 0, 0, T2, 1},
    {"T3k", COPY, 0xFA00, 220, 0, 0, {{R_MLSAME, 0x1000}}, 1},
    /* Read side seen by IRQ address match: T1 and T2 configurations. */
    {"I1p", IRQ, 0xFA00, 220, 0x7D000, 0, T1},
    {"I1A", IRQ, 0xFA00, 220, 0x7FFF8, 0, T1},
    {"I1B", IRQ, 0xFA00, 220, 0x7EFF8, 0, T1},
    {"I1C", IRQ, 0xFA00, 220, 0x79FF8, 0, T1},
    {"I1n", IRQ, 0xFA00, 220, 0x7CFF8, 0, T1},
    {"I0A", IRQ, 0xFA00, 220, 0x7FFF8, 0, {{0xff, 0}}},
    {"I2p", IRQ, 0xFA00, 220, 0x7EC00, 0, T2},
    {"I2A", IRQ, 0xFA00, 220, 0x7FE00, 0, T2},
    {"I2B", IRQ, 0xFA00, 220, 0x7EE00, 0, T2},
    {"I2C", IRQ, 0xFA00, 220, 0x79E00, 0, T2},
    {"I2n", IRQ, 0xFA00, 220, 0x7CFF8, 0, T2},
    /* T3 configuration: the write at 02000h and the read at 01FFEh are outside
       the area; 05000h / 04FFEh are the same sums before the size is taken off. */
    {"I3w", IRQ, 0xFA00, 220, 0x02000, 0, {{R_MLSAME, 0x1000}}},
    {"I3r", IRQ, 0xFA00, 220, 0x01FF8, 0, {{R_MLSAME, 0x1000}}},
    {"I3x", IRQ, 0xFA00, 220, 0x05000, 0, {{R_MLSAME, 0x1000}}},
    {"I3y", IRQ, 0xFA00, 220, 0x04FF8, 0, {{R_MLSAME, 0x1000}}},
    /* Units 100h bytes into each predicted sweep: reached about 128 steps in,
       whatever the start skew. C: 7A100h / 79F00h / 02100h. A: 7FF00h. B:
       7F100h / 7EF00h. The sums before the size is taken off: 7D100h is the
       T1 write window itself, 7CF00h for T2, 05100h for T3. */
    {"M1C", IRQ, 0xFA00, 220, 0x7A100, 0, T1},
    {"M1B", IRQ, 0xFA00, 220, 0x7F100, 0, T1},
    {"M2C", IRQ, 0xFA00, 220, 0x79F00, 0, T2},
    {"M2A", IRQ, 0xFA00, 220, 0x7FF00, 0, T2},
    {"M2B", IRQ, 0xFA00, 220, 0x7EF00, 0, T2},
    {"M2s", IRQ, 0xFA00, 220, 0x7CF00, 0, T2},
    {"M3C", IRQ, 0xFA00, 220, 0x02100, 0, {{R_MLSAME, 0x1000}}},
    {"M3s", IRQ, 0xFA00, 220, 0x05100, 0, {{R_MLSAME, 0x1000}}},
    /* Zero-fill of a 16-byte area, offsets all 0000h or all 0001h. */
    {"Z0off", ZERO, 0xFFFE, 220, 0, kAll0, {{0xff, 0}}},
    {"Z1off", ZERO, 0xFFFE, 220, 0, kAll1, {{0xff, 0}}},
    {"Z0on", ZERO, 0xFFFE, 220, 1, kAll0, {{0xff, 0}}},
    {"Z1on", ZERO, 0xFFFE, 220, 1, kAll1, {{0xff, 0}}},
    /* 64-byte area: only the area is zeroed, the 64 bytes below stay nonzero. */
    {"Z0offA", ZERO, 0xFFF8, 220, 0, kAll0, {{0xff, 0}}},
    {"Z1offA", ZERO, 0xFFF8, 220, 0, kAll1, {{0xff, 0}}},
    {"Z0onA", ZERO, 0xFFF8, 220, 1, kAll0, {{0xff, 0}}},
    {"Z1onA", ZERO, 0xFFF8, 220, 1, kAll1, {{0xff, 0}}},
};

static uint8_t s_buf[CHUNK + SLACK] __attribute__((aligned(4)));
static uint8_t s_small[128 + SLACK] __attribute__((aligned(4)));
static uint8_t s_silent[32] __attribute__((aligned(4)));
static char s_line[400];
static int s_blockFill;

static void wait_status(uint16_t mask, uint16_t value) {
    for (unsigned i = 0; i < 0x10000 && (SPU_STATUS & mask) != value; i++);
}

static void stop_transfer(void) {
    SPU_CTRL = SPU_CTRL & ~0x0030;
    wait_status(0x0030, 0);
}

static void transfer(uint32_t spuAddr, void *buffer, uint32_t size, int read) {
    uint16_t mode = read ? 0x0030 : 0x0020;
    stop_transfer();
    SPU_RAM_DTA = spuAddr >> 3;
    SPU_CTRL = (SPU_CTRL & ~0x0030) | mode;
    wait_status(0x0030, mode);
    SBUS_DEV4_CTRL = (SBUS_DEV4_CTRL & 0xf0ffffff) | (read ? 0x22000000 : 0x20000000);
    DPCR = DPCR | (1 << 19);
    DMA_CTRL[DMA_SPU].MADR = (uint32_t)buffer;
    DMA_CTRL[DMA_SPU].BCR = ((size / 64) << 16) | 16;
    DMA_CTRL[DMA_SPU].CHCR = read ? 0x01000200 : 0x01000201;
    for (unsigned i = 0; i < 0x100000 && (DMA_CTRL[DMA_SPU].CHCR & 0x01000000); i++);
    if (!read) {
        for (unsigned i = 0; i < 0x10000 && !(SPU_STATUS & 0x0080); i++);
    }
    stop_transfer();
}

static uint32_t s_hi;
static uint16_t s_last;

static inline uint32_t now(void) {
    uint16_t v = COUNTERS[2].value;
    if (v < s_last) s_hi += 0x10000u;
    s_last = v;
    return s_hi | v;
}

static inline void timer_restart(void) {
    COUNTERS[2].value = 0;
    s_hi = 0;
    s_last = 0;
}

static void wait_ticks(uint32_t ticks) {
    timer_restart();
    while (now() < ticks);
}

static inline uint32_t irq_off(void) {
    uint32_t sr;
    __asm__ volatile("mfc0 %0, $12" : "=r"(sr));
    __asm__ volatile("mtc0 %0, $12\n nop\n nop" : : "r"(sr & ~1u));
    return sr;
}

static inline void irq_restore(uint32_t sr) { __asm__ volatile("mtc0 %0, $12\n nop\n nop" : : "r"(sr)); }

static inline uint16_t fill_value(uint32_t a) {
    if (a >= 0x7D000u) return (uint16_t)(0x4000u + ((a - 0x7D000u) >> 1));
    if (s_blockFill) return (uint16_t)(0xC000u + (a >> 15));
    return (uint16_t)(0xC000u + ((a >> 1) & 0x3FFFu));
}

static void fill_all(void) {
    for (uint32_t base = FILL_START; base < RAM_END; base += CHUNK) {
        uint32_t len = RAM_END - base;
        if (len > CHUNK) len = CHUNK;
        uint16_t *p = (uint16_t *)s_buf;
        for (uint32_t i = 0; i < len / 2; i++) p[i] = fill_value(base + i * 2);
        transfer(base, s_buf, len, 0);
    }
}

static const char kHex[] = "0123456789abcdef";
static char *hex(char *o, uint32_t v, int digits) {
    for (int i = digits - 1; i >= 0; i--) *o++ = kHex[(v >> (i * 4)) & 15];
    return o;
}

static unsigned s_printed;
static unsigned s_runLen;
static char *s_cursor;

static void flush_run(void) {
    if (s_runLen == 0) return;
    *s_cursor = 0;
    ramsyscall_printf("%s\n", s_line);
    s_runLen = 0;
}

static void emit(uint32_t a, uint16_t v, uint32_t prev) {
    if (s_printed >= MAX_PRINT) return;
    if (s_runLen == 16 || (s_runLen && a != prev + 2)) flush_run();
    if (s_runLen == 0) {
        char *o = s_line;
        *o++ = 'R';
        *o++ = 'W';
        *o++ = '2';
        *o++ = '9';
        *o++ = ' ';
        *o++ = 'D';
        *o++ = ' ';
        o = hex(o, a, 5);
        s_cursor = o;
    }
    *s_cursor++ = ' ';
    s_cursor = hex(s_cursor, v, 4);
    s_runLen++;
    s_printed++;
}

static void dump_diff(const char *name, uint32_t areaStart) {
    unsigned below = 0, inside = 0;
    uint32_t prev = 0;
    s_printed = 0;
    s_runLen = 0;
    for (uint32_t base = FILL_START; base < RAM_END; base += CHUNK) {
        uint32_t len = RAM_END - base;
        if (len > CHUNK) len = CHUNK;
        for (uint32_t i = 0; i < len + SLACK; i++) s_buf[i] = 0;
        transfer(base, s_buf, len + SLACK, 1);
        const uint16_t *p = (const uint16_t *)s_buf;
        for (uint32_t i = 0; i < len / 2; i++) {
            uint32_t a = base + i * 2;
            if (p[i] == fill_value(a)) continue;
            if (a < areaStart) below++; else inside++;
            emit(a, p[i], prev);
            prev = a;
        }
    }
    flush_run();
    ramsyscall_printf("RW29 S %s below=%u inside=%u printed=%u\n", name, below, inside, s_printed);
}

static void load_regs(const struct Arm *arm) {
    volatile uint16_t *rev = (volatile uint16_t *)SPU_REVERB;
    const uint16_t *src = arm->full ? arm->full : kDefaults;
    for (int i = 0; i < 32; i++) rev[i] = src[i];
    for (int i = 0; i < 4; i++) {
        if (arm->ovr[i].reg == 0xff || (i > 0 && arm->ovr[i].reg == 0 && arm->ovr[i].value == 0)) break;
        rev[arm->ovr[i].reg] = arm->ovr[i].value;
    }
}

static void park_voices(void) {
    for (int i = 0; i < 32; i++) s_silent[i] = 0;
    s_silent[1] = 0x04;
    s_silent[17] = 0x03;
    spu_dma_write(SILENT_ADDR, s_silent, 32);
    for (int v = 0; v < 24; v++) {
        SPU_VOICES[v].volumeLeft = 0;
        SPU_VOICES[v].volumeRight = 0;
        SPU_VOICES[v].sampleRate = 0x1000;
        SPU_VOICES[v].sampleStartAddr = SILENT_ADDR >> 3;
        SPU_VOICES[v].sampleRepeatAddr = SILENT_ADDR >> 3;
        SPU_VOICES[v].adsrLo = 0x000f;
        SPU_VOICES[v].adsrHi = 0x80ff;
    }
    SPU_KEY_ON_LOW = 0xffff;
    SPU_KEY_ON_HIGH = 0x00ff;
    wait_ticks(20 * TICKS_PER_STEP);
}

static void run_copy(const struct Arm *arm) {
    uint32_t areaStart = (uint32_t)arm->esa * 8;
    SPU_CTRL = 0xc000;
    wait_status(0x003f, 0x0000);
    load_regs(arm);
    s_blockFill = arm->blockFill;
    fill_all();
    ramsyscall_printf("RW29 ARM %s esa=%04x steps=%u\n", arm->name, arm->esa, arm->steps);
    uint32_t sr = irq_off();
    SPU_REVERB_ADDR = arm->esa;
    SPU_CTRL = 0xc080;
    wait_ticks((uint32_t)arm->steps * TICKS_PER_STEP);
    SPU_CTRL = 0xc000;
    irq_restore(sr);
    wait_status(0x003f, 0x0000);
    dump_diff(arm->name, areaStart);
    s_blockFill = 0;
}

static void run_irq(const struct Arm *arm) {
    uint32_t t[MAX_BURSTS];
    unsigned n = 0, fires = 0;
    SPU_CTRL = 0xc000;
    wait_status(0x003f, 0x0000);
    load_regs(arm);
    SPU_IRQ_ADDR = (uint16_t)(arm->irqUnit >> 3);
    IREG = ~0x0200u;
    uint32_t sr = irq_off();
    SPU_CTRL = 0xc040;
    unsigned pre = (SPU_STATUS & 0x0040) ? 1 : 0;
    SPU_REVERB_ADDR = arm->esa;
    timer_restart();
    SPU_CTRL = 0xc0c0;
    uint32_t limit = (uint32_t)arm->steps * TICKS_PER_STEP, last = 0, x;
    while ((x = now()) < limit) {
        if (SPU_STATUS & 0x0040) {
            if (fires == 0 || x - last > 60) {
                if (n < MAX_BURSTS) t[n] = x;
                n++;
            }
            fires++;
            last = x;
            SPU_CTRL = 0xc080;
            SPU_CTRL = 0xc0c0;
        }
    }
    SPU_CTRL = 0xc000;
    irq_restore(sr);
    char *o = s_line;
    for (unsigned i = 0; i < n && i < MAX_BURSTS; i++) {
        *o++ = ' ';
        o = hex(o, t[i], 5);
    }
    *o = 0;
    ramsyscall_printf("RW29 I %s unit=%05x pre=%u bursts=%u fires=%u t=%s\n", arm->name, arm->irqUnit, pre, n,
                      fires, s_line);
}

static void print_tail(const char *name, const char *when) {
    for (uint32_t i = 0; i < sizeof(s_small); i++) s_small[i] = 0;
    transfer(0x7FF80, s_small, 128 + SLACK, 1);
    char *o = s_line;
    const uint16_t *p = (const uint16_t *)s_small;
    for (int i = 0; i < 64; i++) {
        *o++ = ' ';
        o = hex(o, p[i], 4);
    }
    *o = 0;
    ramsyscall_printf("RW29 Z %s %s 7ff80:%s\n", name, when, s_line);
}

static void run_zero(const struct Arm *arm) {
    uint16_t ctrl = arm->irqUnit ? 0xc080 : 0xc000;
    SPU_CTRL = 0xc000;
    wait_status(0x003f, 0x0000);
    load_regs(arm);
    SPU_REVERB_ADDR = arm->esa;
    SPU_CTRL = ctrl;
    wait_status(0x003f, 0x0000);
    wait_ticks(220 * TICKS_PER_STEP);
    /* Nonzero from 7FF80h, then zeros from the area start (at least 64 bytes). */
    uint32_t zeroStart = (uint32_t)arm->esa * 8;
    if (zeroStart > 0x7FFC0u) zeroStart = 0x7FFC0u;
    uint16_t *p = (uint16_t *)s_small;
    for (int i = 0; i < 64; i++) p[i] = (uint16_t)(0x6000 + i);
    spu_dma_write(0x7FF80, s_small, 128);
    print_tail(arm->name, "nonzero");
    for (int i = 0; i < 64; i++) p[i] = 0;
    spu_dma_write(zeroStart, s_small, 0x80000u - zeroStart);
    print_tail(arm->name, "zero+0");
    wait_ticks(220 * TICKS_PER_STEP);
    print_tail(arm->name, "zero+10ms");
    SPU_CTRL = 0xc000;
    wait_status(0x003f, 0x0000);
}

int main() {
    char rom[33];
    for (unsigned i = 0; i < 32; i++) rom[i] = *(volatile char *)(0xbfc7ff32 + i);
    rom[32] = 0;
    ramsyscall_printf("RW29 START rom=%s\n", rom);

    COUNTERS[2].mode = 0x0200; /* sysclk/8, free running */
    DPCR |= 0x000b0000;
    SPU_CTRL = 0;
    SPU_VOL_MAIN_LEFT = 0;
    SPU_VOL_MAIN_RIGHT = 0;
    SPU_REVERB_LEFT = 0;
    SPU_REVERB_RIGHT = 0;
    SPU_VOL_CD_LEFT = 0;
    SPU_VOL_CD_RIGHT = 0;
    SPU_VOL_EXT_LEFT = 0;
    SPU_VOL_EXT_RIGHT = 0;
    SPU_KEY_OFF_LOW = 0xffff;
    SPU_KEY_OFF_HIGH = 0xffff;
    SPU_PITCH_MOD_LOW = 0;
    SPU_PITCH_MOD_HIGH = 0;
    SPU_NOISE_EN_LOW = 0;
    SPU_NOISE_EN_HIGH = 0;
    SPU_REVERB_EN_LOW = 0;
    SPU_REVERB_EN_HIGH = 0;
    SPU_RAM_DTC = 4;
    SPU_CTRL = 0xc000;
    wait_status(0x003f, 0x0000);
    park_voices();

    for (unsigned a = 0; a < sizeof(kArms) / sizeof(kArms[0]); a++) {
        const struct Arm *arm = &kArms[a];
#ifdef RW29_IRQ_ONLY
        if (arm->kind != IRQ) continue;
#endif
        switch (arm->kind) {
            case COPY: run_copy(arm); break;
            case IRQ: run_irq(arm); break;
            case ZERO: run_zero(arm); break;
        }
    }
    SPU_CTRL = 0xc000;
    ramsyscall_printf("RW29 DONE\n");
    pcsx_exit(0);
    while (1);
    return 0;
}
