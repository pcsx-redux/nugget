/* What 1F8010F8h and 1F8010FCh read back before, during and after DMA.
 *
 * IDLE: 16 back-to-back reads, then 8 reads 20000 cycles apart.
 * OTC: DMA6 (burst, CPU frozen on any bus access, chopping does not latch on DMA6)
 *   for several start addresses and lengths: F8/FC/MADR6/BCR6 before, and the first
 *   read after the store (lands after completion).
 * Sampled runs on DMA2 RAM->GP0 (GP1(04h)=2), where the CPU gets the bus mid-transfer:
 *   sync 0 chopped (GP0(00h) words), sync 1 VRAM write (GP0(A0h), blocks between DREQs).
 *   Loop: {T2, F8, FC, MADR2, BCR2, CHCR2} into RAM until busy clears, plus 4 after.
 *   Printed: every sample where F8, FC, MADR or BCR changed, first and last. */

#include <stdint.h>

#include "common/hardware/dma.h"
#include "common/hardware/hwregs.h"
#include "common/syscalls/syscalls.h"

#define R32(a) (*(volatile uint32_t *)(a))
#define T2V R32(0xbf801120)
#define T2M R32(0xbf801124)
#define F8 R32(0xbf8010f8)
#define FC R32(0xbf8010fc)
#define MADR2 R32(0xbf8010a0)
#define BCR2 R32(0xbf8010a4)
#define CHCR2 R32(0xbf8010a8)
#define MADR6 R32(0xbf8010e0)
#define BCR6 R32(0xbf8010e4)
#define CHCR6 R32(0xbf8010e8)
#define BUSY 0x01000000u
#define NS 1200
#define NF 6

static uint32_t s_ot[4200] __attribute__((aligned(16)));
static uint32_t s_src[4096] __attribute__((aligned(16)));
static uint32_t s_smp[NS * NF];

static void delay(unsigned n) { for (volatile unsigned i = 0; i < n; i++); }

static void waitCycles(uint32_t c) {
    uint32_t acc = 0, last = T2V & 0xffff;
    while (acc < c) {
        uint32_t now = T2V & 0xffff;
        acc += (now - last) & 0xffff;
        last = now;
    }
}

static void idle(void) {
    uint32_t a[16], b[16];
    for (int i = 0; i < 16; i++) {
        a[i] = F8;
        b[i] = FC;
    }
    ramsyscall_printf("IDLE b2b F8:");
    for (int i = 0; i < 16; i++) ramsyscall_printf(" %08x", a[i]);
    ramsyscall_printf("\nIDLE b2b FC:");
    for (int i = 0; i < 16; i++) ramsyscall_printf(" %08x", b[i]);
    ramsyscall_printf("\n");
    for (int i = 0; i < 8; i++) {
        a[i] = F8;
        b[i] = FC;
        waitCycles(20000);
    }
    ramsyscall_printf("IDLE spaced:");
    for (int i = 0; i < 8; i++) ramsyscall_printf(" %08x/%08x", a[i], b[i]);
    ramsyscall_printf("\n");
}

static void otc(uint32_t off, uint32_t n) {
    uint32_t end = ((uint32_t)&s_ot[off + n - 1]) & 0xffffff;
    uint32_t f8a = F8, fca = FC;
    MADR6 = end;
    BCR6 = n;
    CHCR6 = 0x11000002u;
    uint32_t f8b = F8, fcb = FC; /* first bus access after the store waits out the burst */
    uint32_t c = CHCR6, m = MADR6, bc = BCR6;
    delay(200);
    uint32_t f8c = F8, fcc = FC;
    ramsyscall_printf(
        "OTC madr=%06x n=%u before=%08x/%08x after=%08x/%08x later=%08x/%08x chcr=%08x madr=%08x bcr=%08x ot[0]=%08x "
        "ot[1]=%08x\n",
        end, n, f8a, fca, f8b, fcb, f8c, fcc, c, m, bc, s_ot[off], n > 1 ? s_ot[off + 1] : 0);
}

static void summarize(uint32_t t0, int n, int nb);

static void gpuPrep(void) {
    GPU_STATUS = 0x00000000u;
    delay(2000);
    GPU_STATUS = 0x04000002u;
}

static void sampled(const char *name, uint32_t madr, uint32_t bcr, uint32_t chcr, int vram, uint32_t w, uint32_t h) {
    gpuPrep();
    if (vram == 2) {
        GPU_STATUS = 0x04000000u;
        GPU_DATA = 0xc0000000u;
        GPU_DATA = 0x00000000u;
        GPU_DATA = (h << 16) | w;
        delay(500);
        GPU_STATUS = 0x04000003u;
    } else if (vram == 1) {
        GPU_STATUS = 0x04000000u;
        GPU_DATA = 0xa0000000u;
        GPU_DATA = 0x00000000u;
        GPU_DATA = (h << 16) | w;
        GPU_STATUS = 0x04000002u;
    }
    uint32_t f8a = F8, fca = FC;
    MADR2 = madr;
    BCR2 = bcr;
    uint32_t *p = s_smp;
    int n = 0;
    uint32_t t0 = T2V;
    CHCR2 = chcr;
    while (n < NS) {
        p[0] = T2V;
        p[1] = F8;
        p[2] = FC;
        p[3] = MADR2;
        p[4] = BCR2;
        p[5] = CHCR2;
        n++;
        if (!(p[5] & BUSY)) break;
        p += NF;
    }
    int nb = n;
    for (int k = 0; k < 4 && n < NS; k++) {
        p += NF;
        p[0] = T2V;
        p[1] = F8;
        p[2] = FC;
        p[3] = MADR2;
        p[4] = BCR2;
        p[5] = CHCR2;
        n++;
    }
    ramsyscall_printf("RUN %s madr=%06x bcr=%08x chcr=%08x before=%08x/%08x samples=%d busy_until=%d\n", name, madr,
                      bcr, chcr, f8a, fca, n, nb);
    summarize(t0, n, nb);
    if (CHCR2 & BUSY) {
        CHCR2 = 0;
        ramsyscall_printf(" TIMEOUT\n");
    }
}

/* Distinct (F8,FC) values with counts, first 12 transitions, and timing of the run. */
static void summarize(uint32_t t0, int n, int nb) {
    uint32_t v8[8], vc[8], cnt[8];
    int nv = 0, tr = 0;
    uint32_t prevT = t0, acc = 0, tbusy = 0;
    for (int i = 0; i < n; i++) {
        uint32_t *s = &s_smp[i * NF];
        acc += (s[0] - prevT) & 0xffff;
        prevT = s[0];
        if (i == nb - 1) tbusy = acc;
        int k;
        for (k = 0; k < nv; k++)
            if (v8[k] == s[1] && vc[k] == s[2]) break;
        if (k == nv && nv < 8) {
            v8[nv] = s[1];
            vc[nv] = s[2];
            cnt[nv] = 0;
            nv++;
        }
        if (k < 8) cnt[k]++;
        if (i > 0 && tr < 12) {
            uint32_t *q = &s_smp[(i - 1) * NF];
            if (s[1] != q[1] || s[2] != q[2]) {
                ramsyscall_printf("  T i=%d t=%u %08x/%08x->%08x/%08x madr=%08x bcr=%08x chcr=%08x\n", i, acc, q[1],
                                  q[2], s[1], s[2], s[3], s[4], s[5]);
                tr++;
            }
        }
    }
    ramsyscall_printf("  V t_busy_end=%u:", tbusy);
    for (int k = 0; k < nv; k++) ramsyscall_printf(" %08x/%08x x%u", v8[k], vc[k], cnt[k]);
    uint32_t *f = &s_smp[0], *l = &s_smp[(n - 1) * NF];
    ramsyscall_printf("\n  first madr=%08x bcr=%08x last madr=%08x bcr=%08x chcr=%08x\n", f[3], f[4], l[3], l[4], l[5]);
}

#define CHOP(dw, cw) (0x01000101u | ((dw) << 16) | ((cw) << 20))

static uint32_t s_list[64 * 4] __attribute__((aligned(16)));

static void after(const char *what) {
    uint32_t a = F8, b = FC;
    delay(300);
    ramsyscall_printf("AFTER %s first=%08x/%08x settled=%08x/%08x\n", what, a, b, F8, FC);
}

static void spuDma(void) {
    volatile uint16_t *spucnt = (volatile uint16_t *)0xbf801daa;
    volatile uint16_t *spustat = (volatile uint16_t *)0xbf801dae;
    volatile uint16_t *tadr = (volatile uint16_t *)0xbf801da6;
    volatile uint16_t *tctl = (volatile uint16_t *)0xbf801dac;
    uint32_t f8a = F8;
    *spucnt = 0xc000;
    delay(500);
    *tctl = 0x0004;
    *tadr = 0x1000 >> 3;
    *spucnt = 0xc020;
    for (int i = 0; i < 10000 && ((*spustat & 0x30) != 0x20); i++);
    DPCR |= 0x00080000u;
    R32(0xbf8010c0) = ((uint32_t)s_src) & 0xffffff;
    R32(0xbf8010c4) = (4 << 16) | 16;
    R32(0xbf8010c8) = 0x01000201u;
    uint32_t f8b = F8;
    int i;
    for (i = 0; i < 200000 && (R32(0xbf8010c8) & BUSY); i++);
    ramsyscall_printf("SPU before=%08x first=%08x loops=%d chcr=%08x spustat=%04x\n", f8a, f8b, i, R32(0xbf8010c8),
                      *spustat);
    *spucnt = 0xc000;
    after("dma4");
}

static void mdecDma(void) {
    uint32_t f8a = F8;
    R32(0xbf801824) = 0x80000000u;
    delay(500);
    R32(0xbf801824) = 0x40000000u;
    R32(0xbf801820) = 0x40000000u; /* set quant table, luma only: 16 words follow */
    DPCR |= 0x00000008u;
    R32(0xbf801080) = ((uint32_t)s_src) & 0xffffff;
    R32(0xbf801084) = (1 << 16) | 16;
    R32(0xbf801088) = 0x01000201u;
    uint32_t f8b = F8;
    int i;
    for (i = 0; i < 200000 && (R32(0xbf801088) & BUSY); i++);
    ramsyscall_printf("MDEC before=%08x first=%08x loops=%d chcr=%08x mdecstat=%08x\n", f8a, f8b, i, R32(0xbf801088),
                      R32(0xbf801824));
    R32(0xbf801824) = 0x80000000u;
    after("dma0");
}

int main(void) {
    int irqs = enterCriticalSection();
    uint32_t dpcr0 = DPCR;
    T2M = 0;
    for (int i = 0; i < 4096; i++) s_src[i] = 0;
    /* GP0 list: 63 nodes of 1 word (GP0(00h)), then the end marker */
    for (int i = 0; i < 64; i++) {
        uint32_t *nd = &s_list[i * 4];
        uint32_t next = i == 63 ? 0x00ffffffu : (((uint32_t)&s_list[(i + 1) * 4]) & 0xffffff);
        nd[0] = (1u << 24) | next;
        nd[1] = 0;
    }
    ramsyscall_printf("F8FC2-START dpcr=%08x dicr=%08x F8=%08x FC=%08x bios=%s\n", DPCR, DICR, F8, FC,
                      (const char *)0xbfc7ff32);
    DPCR = dpcr0 | 0x08000800u;
    idle();
    uint32_t src = ((uint32_t)s_src) & 0xffffff;
    for (int r = 0; r < 2; r++) {
        ramsyscall_printf("ROUND %d\n", r);
        otc(0, 16);
        after("dma6 16");
        otc(5, 1000);
        after("dma6 1000");
        sampled("2:sync0-burst n=1024", src, 1024, 0x01000001u, 0, 0, 0);
        after("dma2 sync0 burst");
        otc(0, 16);
        after("dma6");
        sampled("2:sync0-chop2/6 n=1024", src, 1024, CHOP(2, 6), 0, 0, 0);
        after("dma2 chop");
        sampled("2:sync0-chop0/7 n=64", src + 0x40, 64, CHOP(0, 7), 0, 0, 0);
        after("dma2 chop");
        otc(0, 16);
        after("dma6");
        sampled("2:sync1-write 16x64", src, (64 << 16) | 16, 0x01000201u, 1, 32, 64);
        after("dma2 sync1 write");
        otc(0, 16);
        after("dma6");
        sampled("2:sync1-read 16x64", src, (64 << 16) | 16, 0x01000200u, 2, 32, 64);
        after("dma2 sync1 read");
        otc(0, 16);
        after("dma6");
        sampled("2:sync2-list 64", ((uint32_t)s_list) & 0xffffff, 0, 0x01000401u, 0, 0, 0);
        after("dma2 sync2");
        otc(0, 16);
        after("dma6");
        spuDma();
        otc(0, 16);
        after("dma6");
        mdecDma();
        sampled("2:sync1-write 8x8 after mdec", src + 0x100, (8 << 16) | 8, 0x01000201u, 1, 16, 8);
        after("dma2 sync1");
    }
    idle();
    GPU_STATUS = 0;
    DPCR = dpcr0;
    ramsyscall_printf("OBS done\n");
    if (irqs) leaveCriticalSection();
    return 0;
}
