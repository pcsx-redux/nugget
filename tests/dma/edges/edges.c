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

// DMA edge cases around DICR interrupts, the bus-error flag, zero lengths, the
// address counter wrapping below zero, the forced-burst pause bit, stopping a
// linked list, the CD-ROM transfer rate and CPU work alongside a transfer.
// The arms use DMA6 (OTC), DMA2 (GPU) and DMA3 (CD-ROM, without a disc); the
// stop value also DMA0 (MDEC-in) and DMA4 (SPU).
//
//   DICR flag: a DMA6 completion sets the channel flag bit (24+n) when only the
//   channel enable bit (16+n) is set; the master enable bit 23 is not needed
//   for the flag, only for bit 31 and the IRQ. An enable set after completion
//   does not raise the flag.
//   Per-block: with DICR bit n set, every sync-1 slice and every linked-list
//   node raises the completion interrupt, not just the end; the channel mask
//   bit (16+n) still gates it, the master bit 23 gates only the IRQ.
//   Bus error: a DMA6 write to an address outside the 8MB RAM window
//   sets DICR bit 15, moves no data, and bit 15 forces bit 31 and raises IRQ3
//   on its 0->1 edge.
//   Wrap: a descending DMA6 whose address counts below 0 continues at FFFFFCh,
//   outside RAM, so those words are lost and bit 15 is raised.
//   Zero length: BC and BS of 0 mean 10000h words. BA of 0 wraps to FFFFh after
//   one block, with the channel still running.
//   Forced burst: CHCR bit 28 reads 0 while the transfer runs. With bit 29 set
//   the transfer does not begin and bit 28 stays set until bit 29 is cleared.
//   Bit 29 has no effect on a DREQ-paced transfer, with bit 28 set or not.
//   Stop in a list: clearing CHCR bit 24 stops at a node boundary, not inside a
//   multi-word node. Writing 0 instead clears the direction and the sync mode
//   as well, and a unit that was about to begin then writes RAM as one burst.
//   CD rate / CPU work: timing, so printed and asserted by threshold, and left
//   to the hardware (CESTER_MAYBE_TEST) because the emulator does not model it.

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

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(

#define P ramsyscall_printf
#define ISTAT (*(volatile uint32_t *)0x1f801070)
#define GP0 (*(volatile uint32_t *)0x1f801810)
#define GP1 (*(volatile uint32_t *)0x1f801814)
#define DEV5 (*(volatile uint32_t *)0x1f801018)
#define COMD (*(volatile uint32_t *)0x1f801020)
#define T2V (*(volatile uint32_t *)0x1f801120)
#define T2M (*(volatile uint32_t *)0x1f801124)
#define BUSY 0x01000000u
#define TRIG 0x10000000u
#define LIMIT 400000u
#define LO24(p) (((uint32_t)(p)) & 0xffffff)

static uint32_t s_big[0x10000 + 64] __attribute__((aligned(16)));
static uint32_t s_buf[1024] __attribute__((aligned(16)));

static void delay(unsigned n) { while (n--) __asm__ volatile(""); }
static int istat3(void) { return (ISTAT >> 3) & 1; }
static int wait(int ch, uint32_t mask) {
    uint32_t n = 0;
    while ((DMA_CTRL[ch].CHCR & mask) && n < LIMIT) n++;
    return n < LIMIT;
}
static void ackDicr(uint32_t dicr) {
    DICR = 0x7f000000u;
    DICR = dicr;
    ISTAT = ~8u;
}
// Only bits 24 and 28 are cleared: see "stop value" below for what a plain 0 does.
static void kill(int ch) {
    DMA_CTRL[ch].CHCR &= ~(BUSY | TRIG);
    delay(2000);
}
static void gpuFlush(void) {
    GP1 = 0x01000000;
    GP1 = 0x04000000;
    delay(500);
}
static void otc(uint32_t madr, uint32_t bcr) {
    DMA_CTRL[6].MADR = madr;
    DMA_CTRL[6].BCR = bcr;
    DMA_CTRL[6].CHCR = 0x11000002;
}

// --- DICR flag gating ---
// Returns DICR after a DMA6 completes with the given DICR enables.
static uint32_t gateResult;
static int gateIstat;
static void gate(uint32_t dicr) {
    for (int i = 0; i < 8; i++) s_buf[i] = 0;
    ackDicr(dicr);
    otc((uint32_t)&s_buf[7], 8);
    wait(6, BUSY);
    delay(200);
    gateResult = DICR;
    gateIstat = istat3();
    ackDicr(0);
}

// DMA6 completes with every enable clear, then the enables are set, no ack between.
static uint32_t lateBefore, lateAfter;
static int lateDone, lateIstat;
static void gateLate(void) {
    s_buf[0] = 0;
    ackDicr(0);
    otc((uint32_t)&s_buf[7], 8);
    lateDone = wait(6, BUSY) && s_buf[0] == 0xffffffu;
    delay(200);
    lateBefore = DICR;
    DICR = 0x00c00000u;
    delay(20);
    lateAfter = DICR;
    lateIstat = istat3();
    ackDicr(0);
}

// --- per-block interrupts ---
static int pbIstat[5], pbSteps;
static uint32_t pbDicr[5];
static void perBlock(uint32_t dicr, int list) {
    for (int i = 0; i < 64; i++) s_buf[i] = 0;
    for (int i = 0; i < 4; i++)
        s_buf[i * 8] = list ? (3u << 24) | (i == 3 ? 0xffffffu : LO24(&s_buf[i * 8 + 8])) : 0;
    gpuFlush();
    uint32_t n = 0;
    while (!(GP1 & TRIG) && n < LIMIT) n++;
    ackDicr(dicr);
    DMA_CTRL[2].MADR = (uint32_t)s_buf;
    DMA_CTRL[2].BCR = list ? 0 : 0x00040008u;
    pbSteps = 0;
    for (int k = 0; k < 5; k++) {
        DMA_CTRL[2].CHCR = list ? 0x11000401u : 0x11000201u;
        wait(2, TRIG);
        delay(2000);
        uint32_t c = DMA_CTRL[2].CHCR;
        pbDicr[k] = DICR;
        pbIstat[k] = istat3();
        pbSteps = k + 1;
        ackDicr(dicr);
        if (!(c & BUSY)) break;
    }
    kill(2);
    gpuFlush();
    ackDicr(0);
}

// --- bus error on data ---
static uint32_t errDicr;
static int errWrote;
static int errAlias; // words changed at the same offset in the 2MB of RAM
static void errOtc(uint32_t madr) {
    volatile uint32_t *alias = (volatile uint32_t *)(0xa0000000u | ((madr - 12) & 0x1ffffc));
    uint32_t before[4];
    for (int i = 0; i < 4; i++) before[i] = alias[i];
    for (int i = 0; i < 8; i++) s_buf[i] = 0xdeadbeefu;
    ackDicr(0x00c00000u);
    otc(madr, 4);
    int ok = wait(6, BUSY);
    delay(200);
    errDicr = DICR;
    errWrote = 0;
    for (int i = 0; i < 8; i++)
        if (s_buf[i] != 0xdeadbeefu) errWrote++;
    if (!ok) kill(6);
    errAlias = 0;
    for (int i = 0; i < 4; i++) {
        if (alias[i] == before[i]) continue;
        errAlias++;
        alias[i] = before[i];
    }
    ackDicr(0);
}

// bit 15 written from a clear DICR forces bit 31 and raises IRQ3 once.
static uint32_t be_d1, be_d2;
static int be_i1, be_iRewrite, be_iAgain;
static void busErrorBit(void) {
    ackDicr(0);
    DICR = 0x00008000u;
    delay(20);
    be_d1 = DICR;
    be_i1 = istat3();
    ISTAT = ~8u;
    DICR = 0x00008000u;
    delay(20);
    be_iRewrite = istat3();
    DICR = 0;
    be_d2 = DICR;
    DICR = 0x00008000u;
    delay(20);
    be_iAgain = istat3();
    ackDicr(0);
}

// --- wrap below 0 ---
// Leaf, no stack use between save and restore of low RAM.
static uint32_t wrapSaveLo[16], wrapSaveHi[8], wrapSeenHi[8];
static uint32_t wrapDicr, wrapWord0;
static __attribute__((noinline)) void wrapRun(uint32_t madr, uint32_t bcr) {
    volatile uint32_t *lo = (volatile uint32_t *)0xa0000000;
    volatile uint32_t *hi = (volatile uint32_t *)0xa01fffe0;
    register int i;
    for (i = 0; i < 16; i++) wrapSaveLo[i] = lo[i];
    for (i = 0; i < 8; i++) wrapSaveHi[i] = hi[i];
    for (i = 0; i < 8; i++) hi[i] = 0x5a5a5a5au;
    DMA_CTRL[6].MADR = madr;
    DMA_CTRL[6].BCR = bcr;
    DMA_CTRL[6].CHCR = 0x11000002;
    for (i = 0; i < 100000; i++)
        if (!(DMA_CTRL[6].CHCR & BUSY)) break;
    DMA_CTRL[6].CHCR = 0;
    wrapWord0 = lo[0];
    for (i = 0; i < 8; i++) wrapSeenHi[i] = hi[i];
    for (i = 0; i < 8; i++) lo[i] = wrapSaveLo[i];
    for (i = 0; i < 8; i++) hi[i] = wrapSaveHi[i];
    wrapDicr = DICR;
}
static int wrapTopUntouched(void) {
    for (int i = 0; i < 8; i++)
        if (wrapSeenHi[i] != 0x5a5a5a5au) return 0;
    return 1;
}
static void wrap(uint32_t madr, uint32_t bcr) {
    ackDicr(0x00c00000u);
    wrapRun(madr, bcr);
    ackDicr(0);
}

// --- zero length ---
// OTC with BCR=0 must write exactly 10000h words; the guard word
// below the last one stays.
static uint32_t zlWritten, zlGuard;
static void zeroLenOtc(uint32_t bcr) {
    uint32_t total = 0x10000u;
    for (uint32_t i = 0; i < total + 8; i++) s_big[i] = 0xdeadbeefu;
    ackDicr(0x00c00000u);
    otc((uint32_t)&s_big[total + 7], bcr);
    wait(6, BUSY);
    zlWritten = 0;
    for (uint32_t i = 8; i < total + 8; i++)
        if (s_big[i] != 0xdeadbeefu) zlWritten++;
    zlGuard = s_big[7];
    ackDicr(0);
}
// sync-1 BS=0 moves a 10000h-word block; BA=0 means 10000h blocks (BA wraps).
static uint32_t zsMadr, zsBcr;
static int zsBusy;
static void zeroLenSlice(uint32_t bcr) {
    for (uint32_t i = 0; i < 0x10000u + 8; i++) s_big[i] = 0;
    gpuFlush();
    ackDicr(0x00840000u);
    DMA_CTRL[2].MADR = (uint32_t)s_big;
    DMA_CTRL[2].BCR = bcr;
    DMA_CTRL[2].CHCR = 0x11000201u;
    wait(2, TRIG);
    delay(2000);
    zsMadr = DMA_CTRL[2].MADR - LO24(s_big);
    zsBcr = DMA_CTRL[2].BCR;
    zsBusy = (DMA_CTRL[2].CHCR & BUSY) != 0;
    kill(2);
    gpuFlush();
    ackDicr(0);
}

// --- forced burst pause ---
static int fbFrozen, fbTrigPaused, fbTrigRunning, fbResumed;
static uint32_t fbMadrPaused, fbMadrEnd, fbChcrPaused, fbChcrRunning;
static void forcedPause(void) {
    gpuFlush();
    GP1 = 0x04000000; /* dir 0, no DREQ */
    delay(200);
    for (int i = 0; i < 1024; i++) s_big[i] = 0;
    ackDicr(0x00840000u);
    DMA_CTRL[2].MADR = (uint32_t)s_big;
    DMA_CTRL[2].BCR = 1024;
    DMA_CTRL[2].CHCR = 0x31620101u; /* sync0 chopped, bit28 force + bit29 pause */
    delay(40000);
    uint32_t c = DMA_CTRL[2].CHCR, m = DMA_CTRL[2].MADR;
    fbChcrPaused = c;
    fbTrigPaused = (c & TRIG) != 0;
    fbFrozen = (c & BUSY) && m == (uint32_t)LO24(s_big);
    DMA_CTRL[2].CHCR = 0x11620101u; /* clear pause, force again */
    delay(20);
    c = fbChcrRunning = DMA_CTRL[2].CHCR;
    fbTrigRunning = (c & (BUSY | TRIG)) == BUSY;
    fbResumed = wait(2, BUSY);
    fbMadrPaused = m - LO24(s_big);
    fbMadrEnd = DMA_CTRL[2].MADR - LO24(s_big);
    kill(2);
    gpuFlush();
    ackDicr(0);
}
// bit 29 set once the burst has begun does not hold it back.
static int fbLateBusy, fbLateDone;
static uint32_t fbLateMadr;
static void forcedLate(void) {
    gpuFlush();
    GP1 = 0x04000000;
    delay(200);
    for (int i = 0; i < 1024; i++) s_big[i] = 0;
    ackDicr(0x00840000u);
    DMA_CTRL[2].MADR = (uint32_t)s_big;
    DMA_CTRL[2].BCR = 1024;
    DMA_CTRL[2].CHCR = 0x11620101u;
    delay(200);
    fbLateBusy = (DMA_CTRL[2].CHCR & (BUSY | TRIG)) == BUSY;
    DMA_CTRL[2].CHCR = 0x21620101u;
    fbLateDone = wait(2, BUSY);
    fbLateMadr = DMA_CTRL[2].MADR - LO24(s_big);
    kill(2);
    gpuFlush();
    ackDicr(0);
}
// bit 29 has no effect on a DREQ-paced transfer.
static int fbDreqOk;
static uint32_t fbDreqMadr;
static void forcedDreq(void) {
    gpuFlush();
    GP1 = 0x04000002; /* dir CPU->GP0, DREQ paced */
    delay(200);
    for (int i = 0; i < 1024; i++) s_big[i] = 0;
    ackDicr(0x00840000u);
    DMA_CTRL[2].MADR = (uint32_t)s_big;
    DMA_CTRL[2].BCR = 1024;
    DMA_CTRL[2].CHCR = 0x21620101u; /* bit29 set, DREQ paced */
    fbDreqOk = wait(2, BUSY);
    fbDreqMadr = DMA_CTRL[2].MADR - LO24(s_big);
    kill(2);
    gpuFlush();
    ackDicr(0);
}
// Bits 28 and 29 together while the GPU asks for data: how far the transfer is
// after 40000 turns.
static int bpHeld;
static uint32_t bpChcr, bpMadr;
static void bothBitsDreq(uint32_t mode, uint32_t bcr) {
    gpuFlush();
    GP1 = 0x04000002;
    delay(200);
    for (int i = 0; i < 1024; i++) s_big[i] = 0;
    ackDicr(0x00840000u);
    DMA_CTRL[2].MADR = (uint32_t)s_big;
    DMA_CTRL[2].BCR = bcr;
    DMA_CTRL[2].CHCR = 0x31000000u | mode;
    delay(40000);
    bpChcr = DMA_CTRL[2].CHCR;
    bpMadr = DMA_CTRL[2].MADR - LO24(s_big);
    bpHeld = (bpChcr & BUSY) != 0;
    kill(2);
    gpuFlush();
    ackDicr(0);
}

// --- stop in a list ---
// Build `nodes` nodes of `words` numbered GP0(E1h) words; node k word i holds
// k*step+i, so the last word of node k is k*step+words. Stop at swept delays
// and record the last E1h word GPUSTAT shows: it must always be a node
// boundary (k*step+words), never an interior word.
static uint32_t s_nodeLast[6];
static void buildNodes(int nodes, int words, int step) {
    uint32_t *p = s_buf;
    for (int k = 0; k < nodes; k++) {
        p[0] = ((uint32_t)words << 24) | (k == nodes - 1 ? 0xffffffu : LO24(p + words + 1));
        for (int i = 1; i <= words; i++) p[i] = 0xe1000000u | (k * step + i);
        s_nodeLast[k] = k * step + words;
        p += words + 1;
    }
}
static int isBoundary(uint32_t last, int nodes) {
    if (last == 0) return 1;
    for (int k = 0; k < nodes; k++)
        if (last == s_nodeLast[k]) return 1;
    return 0;
}
// Start channel s_ch with `start`, wait n loops, write `stop` to CHCR. The RAM load
// after it makes more of the stops land as a unit begins: about half of them or
// more, against one in fifteen with nops there.
static int s_ch = 2;
static __attribute__((noinline)) void stopAfter(uint32_t n, uint32_t start, uint32_t stop) {
    __asm__ volatile(".set push\n.set noreorder\n.set noat\n"
                     "move  $t0, %4\n"
                     "sw    %1, 0($t0)\n"
                     "move  $t2, %0\n"
                     "1: bnez $t2, 1b\n"
                     "addiu $t2, $t2, -1\n"
                     "sw    %2, 0($t0)\n"
                     "lw    $t2, 0(%3)\n"
                     "nop\n"
                     ".set pop\n"
                     :
                     : "r"(n), "r"(start), "r"(stop), "r"(s_buf), "r"(0xbf801088u + s_ch * 16)
                     : "t0", "t2", "memory");
}
static int stopBad, stopCut, stopMid, stopEnd;
static uint32_t stopLow, stopHigh;
static void stopList(int nodes, int words, int step) {
    stopBad = 0;
    stopCut = 0;
    stopMid = 0;
    stopEnd = 0;
    stopLow = 0xffffffffu;
    stopHigh = 0;
    GP0 = 0xe1000000;
    for (uint32_t d = 0; d < 400; d++) {
        buildNodes(nodes, words, step);
        gpuFlush();
        GP0 = 0xe1000000;
        GP1 = 0x04000002;
        delay(200);
        DMA_CTRL[2].MADR = (uint32_t)s_buf;
        DMA_CTRL[2].BCR = 0;
        stopAfter(d, 0x01000401u, 0x00000401u);
        delay(20000);
        uint32_t last = GP1 & 0x7ff;
        if (last < stopLow) stopLow = last;
        if (last > stopHigh) stopHigh = last;
        if (last && last < s_nodeLast[nodes - 1]) stopMid++;
        if (last == s_nodeLast[nodes - 1]) stopEnd++;
        if (!isBoundary(last, nodes)) {
            stopBad++;
            if ((last & (step - 1)) != (uint32_t)(words & (step - 1))) stopCut++;
            if (stopBad <= 4) P("STOP non-boundary d=%u last=%u\n", d, last);
        }
        kill(2);
    }
    gpuFlush();
    GP0 = 0xe1000000;
}

// --- stop value ---
// A stop that lands as the channel begins a node or block does not cancel that
// unit: it runs under the CHCR value just written. 0 also clears bit 0 and bits
// 9-10, so the unit becomes a device-to-RAM burst of BCR words at MADR.
#define FILL 0xe1000000u
#define SV_WORDS (0x10000u + 64) /* a full 10000h words from any node */
static int svHits, svWrongLen, svWrongAt, svMid;
static uint32_t svWords;
static void stopValue(uint32_t start, uint32_t stop, uint32_t bcr, uint32_t scan, uint32_t delays) {
    svHits = 0;
    svMid = 0;
    svWrongLen = 0;
    svWrongAt = 0;
    svWords = 0;
    uint32_t want = (bcr & 0xffff) ? (bcr & 0xffff) : 0x10000u;
    for (uint32_t i = 0; i < scan; i++) s_big[i] = FILL;
    for (uint32_t d = 0; d < delays; d++) {
        // five nodes of 15 words, 16 words apart
        for (uint32_t k = 0; k < 5; k++) s_big[k * 16] = (15u << 24) | (k == 4 ? 0xffffffu : LO24(&s_big[k * 16 + 16]));
        gpuFlush();
        GP1 = 0x04000002;
        delay(200);
        DMA_CTRL[2].MADR = (uint32_t)s_big;
        DMA_CTRL[2].BCR = bcr;
        stopAfter(d, start, stop);
        delay(200000);
        uint32_t at = (DMA_CTRL[2].MADR - LO24(s_big)) / 4;
        if (at && at < 80) svMid++; /* stopped with part of the data sent */
        uint32_t n = 0;
        uint32_t first = 0;
        for (uint32_t i = 0; i < scan; i++) {
            uint32_t was = (i < 80 && !(i & 15)) ? (15u << 24) | (i == 64 ? 0xffffffu : LO24(&s_big[i + 16])) : FILL;
            if (s_big[i] == was) continue;
            if (!n) first = i;
            n++;
            s_big[i] = FILL;
        }
        if (!n) continue;
        svHits++;
        svWords = n;
        if (n != want) svWrongLen++;
        if (first != at) svWrongAt++;
    }
    gpuFlush();
}

// The same on the MDEC-in and SPU channels, in blocks.
#define MD0 (*(volatile uint32_t *)0xbf801820)
#define MD1 (*(volatile uint32_t *)0xbf801824)
#define SPUCNT (*(volatile uint16_t *)0xbf801daa)
#define SPUSTAT (*(volatile uint16_t *)0xbf801dae)
#define SPU_ADDR (*(volatile uint16_t *)0xbf801da6)
#define SPU_TCTRL (*(volatile uint16_t *)0xbf801dac)
static void spuMode(unsigned mode) {
    SPUCNT = (SPUCNT & ~0x0030u) | (mode << 4);
    uint32_t n = 0;
    while ((SPUSTAT & 0x0030u) != (mode << 4) && n < 100000) n++;
}
static void deviceReady(int ch) {
    if (ch == 0) {
        MD1 = 0x80000000u;
        delay(200);
        MD1 = 0x60000000u;
        delay(200);
        MD0 = 0x40000001u; /* two quant tables, 20h words */
    } else {
        spuMode(0);
        SPU_ADDR = 0x10000 >> 3;
        spuMode(2);
    }
    delay(200);
}
static void stopValueOn(int ch, uint32_t stop, uint32_t bcr, uint32_t delays) {
    uint32_t want = bcr & 0xffff;
    uint32_t total = want * (bcr >> 16);
    svHits = 0;
    svMid = 0;
    svWrongLen = 0;
    svWrongAt = 0;
    SPUCNT = 0xc000;
    SPU_TCTRL = 4;
    s_ch = ch;
    for (uint32_t d = 0; d < delays; d++) {
        for (uint32_t i = 0; i < 256; i++) s_big[i] = 0x01010100u + i;
        deviceReady(ch);
        DMA_CTRL[ch].MADR = (uint32_t)s_big;
        DMA_CTRL[ch].BCR = bcr;
        stopAfter(d, 0x01000201u, stop);
        delay(3000);
        uint32_t at = (DMA_CTRL[ch].MADR - LO24(s_big)) / 4;
        if (at && at < total) svMid++;
        uint32_t n = 0;
        uint32_t first = 0;
        for (uint32_t i = 0; i < 256; i++) {
            if (s_big[i] == 0x01010100u + i) continue;
            if (!n) first = i;
            n++;
        }
        if (!n) continue;
        svHits++;
        if (n != want) svWrongLen++;
        if (first != at) svWrongAt++;
    }
    MD1 = 0x80000000u;
    spuMode(0);
    s_ch = 2;
}

// --- restart of a stopped list ---
// Each node adds 1 to one pixel of a black row, so a node that is lost leaves 0
// and a node sent twice leaves 2.
#define DOTS 128
#define DOT_ROW (400u << 16)
static int rsMid, rsBadStop, rsBadEnd, rsBadMadr;
static uint32_t s_row[DOTS / 2];
static void readRow(void) {
    GP1 = 0x04000000;
    GP0 = 0xc0000000;
    GP0 = DOT_ROW;
    GP0 = (1u << 16) | DOTS;
    uint32_t n = 0;
    while (!(GP1 & 0x08000000u) && n < LIMIT) n++;
    for (int i = 0; i < DOTS / 2; i++) s_row[i] = GP0;
}
// Pixels that are not 1 below `sent`, or not 0 from there on.
static int wrongDots(uint32_t sent) {
    int bad = 0;
    for (uint32_t i = 0; i < DOTS; i++)
        if (((s_row[i / 2] >> (16 * (i & 1))) & 0xffff) != (i < sent ? 0x0421u : 0)) bad++;
    return bad;
}
static void restartList(uint32_t delays, uint32_t step) {
    rsMid = 0;
    rsBadStop = 0;
    rsBadEnd = 0;
    rsBadMadr = 0;
    for (uint32_t k = 0; k < DOTS; k++) {
        s_buf[k * 3] = (2u << 24) | (k == DOTS - 1 ? 0xffffffu : LO24(&s_buf[k * 3 + 3]));
        s_buf[k * 3 + 1] = 0x6a080808u; /* one pixel, semi-transparent */
        s_buf[k * 3 + 2] = DOT_ROW | k;
    }
    for (uint32_t d = 0; d < delays; d++) {
        gpuFlush();
        GP0 = 0xe1000020u; /* B+F */
        GP0 = 0xe3000000u;
        GP0 = 0xe4000000u | (511u << 10) | 1023u;
        GP0 = 0xe5000000u;
        GP0 = 0xe6000000u;
        GP0 = 0x02000000u;
        GP0 = DOT_ROW;
        GP0 = (1u << 16) | DOTS;
        delay(2000);
        GP1 = 0x04000002;
        DMA_CTRL[2].MADR = (uint32_t)s_buf;
        DMA_CTRL[2].BCR = 0;
        stopAfter(d * step, 0x01000401u, 0x00000401u);
        delay(5000);
        uint32_t madr = DMA_CTRL[2].MADR;
        uint32_t sent = madr == 0xffffffu ? DOTS : (madr - LO24(s_buf)) / 12;
        readRow();
        if (sent > DOTS || (sent < DOTS && madr != LO24(&s_buf[sent * 3]))) rsBadMadr++;
        if (wrongDots(sent)) rsBadStop++;
        if (sent == 0 || sent >= DOTS) continue;
        rsMid++;
        GP1 = 0x04000002;
        DMA_CTRL[2].CHCR = 0x01000401u; /* MADR as the stop left it */
        if (!wait(2, BUSY)) kill(2);
        delay(5000);
        readRow();
        if (wrongDots(DOTS) || DMA_CTRL[2].MADR != 0xffffffu) rsBadEnd++;
    }
    gpuFlush();
}

// --- forced list ---
// Four nodes with one GP0(E1h) word each, while the GPU does not ask for data.
// Returns the nodes that went, by D2_MADR. flSeen is the last word that arrived.
static uint32_t flChcr, flSeen;
static int forcedList(uint32_t chcr) {
    for (int k = 0; k < 4; k++) {
        s_buf[k * 4] = (1u << 24) | (k == 3 ? 0xffffffu : LO24(&s_buf[k * 4 + 4]));
        s_buf[k * 4 + 1] = 0xe1000001u + k;
    }
    gpuFlush();
    GP0 = 0xe1000000;
    DMA_CTRL[2].MADR = (uint32_t)s_buf;
    DMA_CTRL[2].BCR = 0;
    DMA_CTRL[2].CHCR = chcr;
    delay(20000);
    flChcr = DMA_CTRL[2].CHCR;
    uint32_t madr = DMA_CTRL[2].MADR;
    flSeen = GP1 & 0x7ff;
    DMA_CTRL[2].CHCR = 0x00000401u;
    delay(2000);
    gpuFlush();
    GP0 = 0xe1000000;
    return madr == 0xffffffu ? 4 : (int)(madr - LO24(s_buf)) / 16;
}

// --- CD-ROM rate ---
// Tenths of a cycle per word: 512 words against 256, the shortest of eight runs
// each. The time is taken around a loop that polls CHCR.
static uint32_t s_cdMin[2], s_cdMax[2];
static uint32_t cdRate(uint32_t dev5, uint32_t com, uint32_t chcr) {
    uint32_t d0 = DEV5, c0 = COMD;
    *(volatile uint8_t *)0x1f801800 = 0;
    *(volatile uint8_t *)0x1f801803 = 0x80; /* BFRD */
    delay(500);
    DEV5 = dev5;
    COMD = com;
    (void)DEV5;
    int stuck = 0;
    for (int k = 0; k < 2; k++) {
        s_cdMin[k] = 0xffffu;
        s_cdMax[k] = 0;
        for (int r = 0; r < 9; r++) {
            DMA_CTRL[3].MADR = (uint32_t)s_buf;
            DMA_CTRL[3].BCR = 0x00010000u | (256u << k);
            uint32_t t0 = T2V;
            DMA_CTRL[3].CHCR = chcr;
            int ok = wait(3, BUSY);
            uint32_t t = (T2V - t0) & 0xffff;
            if (!ok) { kill(3); stuck = 1; }
            if (!r) continue; /* fills the i-cache */
            if (t < s_cdMin[k]) s_cdMin[k] = t;
            if (t > s_cdMax[k]) s_cdMax[k] = t;
        }
    }
    DEV5 = d0;
    COMD = c0;
    *(volatile uint8_t *)0x1f801800 = 0;
    *(volatile uint8_t *)0x1f801803 = 0;
    return stuck ? 0 : (s_cdMin[1] - s_cdMin[0]) * 10 / 256;
}

// --- CPU work during a transfer ---
// Each work function starts a DMA6 4096-word OTC burst, runs the work body,
// and returns root-counter-2 cycles. Compared to the same body with no DMA.
// The first lap has the start bits clear. It fills the i-cache: a miss during the
// burst would wait for the bus as well.
#define WORK(NAME, BODY)                                                                   \
    static __attribute__((noinline)) uint32_t NAME(int start) {                            \
        volatile uint32_t *chcr = (volatile uint32_t *)0xbf8010e8;                         \
        uint32_t t0, t1;                                                                   \
        int lap = 1;                                                                       \
        DMA_CTRL[6].MADR = (uint32_t)&s_big[4095];                                         \
        DMA_CTRL[6].BCR = 4096;                                                            \
        do {                                                                               \
            __asm__ volatile("" : "+r"(lap)); /* no unrolling */                           \
            __asm__ volatile(".set push\n.set noreorder\n.set noat\n"                      \
                             "lw %0, 0(%2)\n"                                              \
                             "sw %4, 0(%3)\n"                                              \
                             ".rept 16\nnop\n.endr\n" BODY                                 \
                             "lw %1, 0(%2)\n"                                              \
                             ".set pop\n"                                                  \
                             : "=&r"(t0), "=&r"(t1)                                        \
                             : "r"(0xbf801120), "r"(chcr),                                 \
                               "r"(start && !lap ? 0x11000002u : 0x00000002u), "r"(s_buf), \
                               "r"(0x1f800000)                                             \
                             : "t2", "t3", "t4", "t7", "memory");                          \
        } while (lap--);                                                                   \
        wait(6, BUSY);                                                                     \
        return (t1 - t0) & 0xffff;                                                         \
    }
#define ALU "li $t7, 2500\n9: addiu $t7, $t7, -1\nbnez $t7, 9b\nnop\n"
#define STR(N) ".set Loff,0\n.rept " #N "\nsw $zero, Loff(%5)\n.set Loff,Loff+4\n.endr\n"
WORK(wAlu, ALU)
WORK(wCop0, "li $t7, 1200\n9: mfc0 $t2, $12\naddiu $t7, $t7, -1\nmtc0 $t2, $12\nnop\nbnez $t7, 9b\nnop\n")
WORK(wGte, "li $t7, 400\n9: nop\ncop2 0x0180001\naddiu $t7, $t7, -1\nmfc2 $t2, $14\nnop\nbnez $t7, 9b\nnop\n")
WORK(wLoadUse, "lw $t2, 0(%5)\nnop\naddu $t4, $t2, $t2\n" ALU)
// Same load, result never read: issuing it costs nothing, so no stall.
WORK(wLoadNoUse, "lw $t2, 0(%5)\nnop\n" ALU)
WORK(wStore4, STR(4) ALU)
WORK(wStore5, STR(5) ALU)
static uint32_t best(uint32_t (*f)(int), int start) {
    uint32_t b = 0xffffu;
    for (int i = 0; i < 4; i++) {
        uint32_t v = f(start);
        if (v < b) b = v;
    }
    return b;
}

static int s_crit;
static uint32_t s_dpcr, s_dicr;
static uint32_t s_t2mode;
static uint16_t s_spucnt;

)

CESTER_BEFORE_ALL(dma_edges,
    s_crit = enterCriticalSection();
    s_dpcr = DPCR;
    s_dicr = DICR & 0x00ff003fu;
    s_t2mode = T2M;
    s_spucnt = SPUCNT;
    T2M = 0;
    DPCR = 0x07654321u | 0x08088808u; /* enable DMA0, 2, 3, 4 and 6 */
    ackDicr(0);
)

CESTER_AFTER_ALL(dma_edges,
    DPCR = s_dpcr;
    SPUCNT = s_spucnt;
    T2M = s_t2mode & 0x3ff;
    ackDicr(s_dicr);
    if (s_crit) leaveCriticalSection();
)

// ---- DICR flag gating by the enable bits ----

// The channel enable bit (16+n) alone sets the flag bit (24+n); bit 31 stays 0.
CESTER_MAYBE_TEST(dicr_flag_channel_enable_only, dma_edges,
    gate(0x00400000u); /* DMA6 channel enable (bit 22) only */
    P("GATE chan-only DICR=%08x ISTAT3=%d\n", gateResult, gateIstat);
    cester_assert_uint_eq(0x40000000u, gateResult & 0x40000000u); /* flag set */
    cester_assert_uint_eq(0u, gateResult & 0x80000000u);          /* bit 31 clear */
    cester_assert_int_eq(0, gateIstat);                           /* no IRQ */
)

// The master enable bit 23 alone sets no flag.
CESTER_TEST(dicr_flag_master_only, dma_edges,
    gate(0x00800000u);
    P("GATE master-only DICR=%08x\n", gateResult);
    cester_assert_uint_eq(0u, gateResult & 0x40000000u);
)

// Both set: flag, bit 31 and IRQ3.
CESTER_TEST(dicr_flag_both, dma_edges,
    gate(0x00c00000u);
    P("GATE both DICR=%08x ISTAT3=%d\n", gateResult, gateIstat);
    cester_assert_uint_eq(0x40000000u, gateResult & 0x40000000u);
    cester_assert_uint_eq(0x80000000u, gateResult & 0x80000000u);
    cester_assert_int_eq(1, gateIstat);
)

// Enables set only AFTER the transfer finished do not raise the flag.
CESTER_TEST(dicr_flag_not_retroactive, dma_edges,
    gateLate();
    P("GATE late done=%d DICR=%08x then %08x ISTAT3=%d\n", lateDone, lateBefore, lateAfter, lateIstat);
    cester_assert_int_eq(1, lateDone);
    cester_assert_uint_eq(0u, lateBefore & 0xc0000000u);
    cester_assert_uint_eq(0x00c00000u, lateAfter);
    cester_assert_int_eq(0, lateIstat);
)

// ---- per-block interrupts ----

// The per-block bits read back as written for channels 0-5. Bit 6 and the
// unused bits 7-14 read 0.
CESTER_TEST(perblock_bits_readback, dma_edges,
    DICR = 0x0000003fu;
    uint32_t a = DICR;
    DICR = 0x0000007fu;
    uint32_t b = DICR;
    DICR = 0x00007f80u;
    uint32_t c = DICR;
    P("PERBLOCK readback 3f=%08x 7f=%08x 7f80=%08x\n", a, b, c);
    cester_assert_uint_eq(0x3fu, a);
    cester_assert_uint_eq(0x3fu, b);
    cester_assert_uint_eq(0u, c);
    ackDicr(0);
)

// DICR bit n clear: the interrupt fires only at whole-transfer end.
CESTER_MAYBE_TEST(perblock_off, dma_edges,
    perBlock(0x00840000u, 0);
    P("PERBLOCK off steps=%d i0=%d i_last=%d\n", pbSteps, pbIstat[0], pbIstat[pbSteps - 1]);
    cester_assert_int_eq(4, pbSteps);
    cester_assert_int_eq(0, pbIstat[0]);
    cester_assert_int_eq(0, pbIstat[1]);
    cester_assert_int_eq(0, pbIstat[2]);
    cester_assert_int_eq(1, pbIstat[3]);
)

// DICR bit n set: every slice raises the interrupt.
CESTER_MAYBE_TEST(perblock_on, dma_edges,
    perBlock(0x00840004u, 0);
    P("PERBLOCK on steps=%d i0=%d i1=%d\n", pbSteps, pbIstat[0], pbIstat[1]);
    cester_assert_int_eq(4, pbSteps);
    cester_assert_int_eq(1, pbIstat[0]);
    cester_assert_int_eq(1, pbIstat[1]);
    cester_assert_int_eq(1, pbIstat[2]);
)

// Every linked-list node raises it too.
CESTER_MAYBE_TEST(perblock_on_list, dma_edges,
    perBlock(0x00840004u, 1);
    P("PERBLOCK list steps=%d i0=%d i1=%d\n", pbSteps, pbIstat[0], pbIstat[1]);
    cester_assert_int_eq(4, pbSteps);
    cester_assert_int_eq(1, pbIstat[0]);
    cester_assert_int_eq(1, pbIstat[1]);
)

// The channel mask bit (16+n) gates the per-block flag: without it, nothing.
CESTER_TEST(perblock_masked, dma_edges,
    perBlock(0x00800004u, 0); /* bit 2 + master, no bit 18 */
    P("PERBLOCK masked steps=%d i0=%d dicr0=%08x\n", pbSteps, pbIstat[0], pbDicr[0]);
    if (!PCSX_TESTS) cester_assert_int_eq(4, pbSteps); /* the slices ran, one per step */
    cester_assert_int_eq(0, pbIstat[0]);
    cester_assert_uint_eq(0u, pbDicr[0] & 0x04000000u);
)

// Master bit 23 clear: the flag is set per block but no IRQ is raised.
CESTER_MAYBE_TEST(perblock_no_master, dma_edges,
    perBlock(0x00040004u, 0); /* bit 2 + bit 18, no master */
    P("PERBLOCK no-master i0=%d dicr0=%08x\n", pbIstat[0], pbDicr[0]);
    cester_assert_uint_eq(0x04000000u, pbDicr[0] & 0x04000000u);
    cester_assert_int_eq(0, pbIstat[0]);
)

// ---- bus error on data ----

// A DMA6 write to a valid RAM address raises no error and moves the data.
CESTER_TEST(bus_error_valid, dma_edges,
    errOtc((uint32_t)&s_buf[3]);
    P("ERR valid DICR=%08x wrote=%d\n", errDicr, errWrote);
    cester_assert_uint_eq(0u, errDicr & 0x00008000u);
    cester_assert_int_eq(4, errWrote);
)

// A DMA6 write to an address above 8MB sets bit 15 and moves nothing.
CESTER_MAYBE_TEST(bus_error_above_8mb, dma_edges,
    errOtc(0x00800010u);
    P("ERR >8MB DICR=%08x changed=%d\n", errDicr, errAlias);
    cester_assert_uint_eq(0x00008000u, errDicr & 0x00008000u);
    cester_assert_int_eq(0, errAlias);
)

CESTER_MAYBE_TEST(bus_error_far, dma_edges,
    errOtc(0x00fffffcu);
    P("ERR fffffc DICR=%08x changed=%d\n", errDicr, errAlias);
    cester_assert_uint_eq(0x00008000u, errDicr & 0x00008000u);
    cester_assert_int_eq(0, errAlias);
)

// Writing bit 15 from a clear DICR forces bit 31 and raises IRQ3 on the edge.
CESTER_TEST(bus_error_bit_edge, dma_edges,
    busErrorBit();
    P("ERRBIT d1=%08x i1=%d rewrite=%d d2=%08x again=%d\n", be_d1, be_i1, be_iRewrite, be_d2, be_iAgain);
    cester_assert_uint_eq(0x80008000u, be_d1); /* bit 15 forces bit 31 */
    cester_assert_int_eq(1, be_i1);            /* 0->1 edge raises IRQ3 */
    cester_assert_int_eq(0, be_iRewrite);      /* a second write while set: no edge */
    cester_assert_uint_eq(0u, be_d2);
    cester_assert_int_eq(1, be_iAgain);        /* clear then set: edge again */
)

// ---- address wrap below 0 ----

// Counting down past 0 continues at FFFFFCh, outside RAM: bit 15 set, those
// words are not written, and the top of RAM is untouched.
CESTER_TEST(wrap_below_zero, dma_edges,
    wrap(0x00000008u, 8);
    P("WRAP below0 DICR=%08x word0=%08x topUntouched=%d\n", wrapDicr, wrapWord0, wrapTopUntouched());
    cester_assert_uint_eq(0x00008000u, wrapDicr & 0x00008000u);
    cester_assert_int_eq(1, wrapTopUntouched());
    cester_assert_uint_eq(0x00fffffcu, wrapWord0); /* [0] points at the wrapped FFFFFC */
)

// A descending transfer that ends at 0, without passing below it, raises no error.
CESTER_TEST(wrap_no_underflow, dma_edges,
    wrap(0x00000008u, 3);
    P("WRAP exact DICR=%08x word0=%08x\n", wrapDicr, wrapWord0);
    cester_assert_uint_eq(0u, wrapDicr & 0x00008000u);
    cester_assert_uint_eq(0x00ffffffu, wrapWord0); /* terminator, no wrap */
)

// ---- zero lengths ----

// BC = 0 means 10000h words.
CESTER_TEST(zero_bc_otc, dma_edges,
    zeroLenOtc(0);
    P("ZERO bc=0 written=%u guard=%08x\n", zlWritten, zlGuard);
    cester_assert_uint_eq(0x10000u, zlWritten);
    cester_assert_uint_eq(0xdeadbeefu, zlGuard);
)

// A 10000h-word result is reached by BC = 0, not by BC = FFFFh.
CESTER_TEST(bc_ffff_otc, dma_edges,
    zeroLenOtc(0xffffu);
    P("ZERO bc=ffff written=%u\n", zlWritten);
    cester_assert_uint_eq(0xffffu, zlWritten);
)

// BS = 0 moves a 10000h-word block (MADR advances 10000h words = 40000h bytes).
CESTER_MAYBE_TEST(zero_bs_slice, dma_edges,
    zeroLenSlice(0x00020000u); /* BA=2, BS=0 */
    P("ZERO bs=0 madr=%08x bcr=%08x\n", zsMadr, zsBcr);
    cester_assert_uint_eq(0x00040000u, zsMadr);
)

// BA = 0: after one block BA reads FFFFh and the channel is still busy.
CESTER_MAYBE_TEST(zero_ba_slice, dma_edges,
    zeroLenSlice(0x00000001u); /* BA=0, BS=1 */
    P("ZERO ba=0 madr=%08x bcr=%08x\n", zsMadr, zsBcr);
    cester_assert_uint_eq(0xffff0001u, zsBcr);
    cester_assert_int_eq(1, zsBusy); /* more blocks to go */
)

// ---- forced-burst pause ----

// Bit 29 set freezes a forced burst (MADR pinned at the start) until cleared;
// then it runs and completes. Bit 28 stays set during the pause, and reads 0
// while the transfer runs.
CESTER_MAYBE_TEST(forced_burst_pause, dma_edges,
    forcedPause();
    P("FORCED pause CHCR paused=%08x running=%08x\n", fbChcrPaused, fbChcrRunning);
    P("FORCED pause frozen=%d madrPaused=%08x resumed=%d madrEnd=%08x\n", fbFrozen, fbMadrPaused, fbResumed,
      fbMadrEnd);
    cester_assert_int_eq(1, fbFrozen);
    cester_assert_int_eq(1, fbTrigPaused);
    cester_assert_int_eq(1, fbTrigRunning);
    cester_assert_int_eq(1, fbResumed);
    cester_assert_uint_eq(0x1000u, fbMadrEnd);
)

// Bit 29 set after the burst has begun does not stop it.
CESTER_MAYBE_TEST(forced_burst_late_pause, dma_edges,
    forcedLate();
    P("FORCED late busy=%d done=%d madr=%08x\n", fbLateBusy, fbLateDone, fbLateMadr);
    cester_assert_int_eq(1, fbLateBusy);
    cester_assert_int_eq(1, fbLateDone);
    cester_assert_uint_eq(0x1000u, fbLateMadr);
)

// Bit 29 has no effect on a DREQ-paced transfer: it runs to completion.
CESTER_TEST(forced_pause_dreq_noeffect, dma_edges,
    forcedDreq();
    P("FORCED dreq ok=%d madr=%08x\n", fbDreqOk, fbDreqMadr);
    cester_assert_int_eq(1, fbDreqOk);
    if (!PCSX_TESTS) cester_assert_uint_eq(0x1000u, fbDreqMadr); /* all 1024 words went */
)

// The pause needs a missing request: with bits 28 and 29 both set while the GPU
// asks for data, every transfer runs to its end. A burst leaves bit 28 set then,
// as the request began it. A transfer in blocks clears it.
CESTER_MAYBE_TEST(forced_pause_with_dreq, dma_edges,
    static const uint32_t modes[] = {0x00000001u, 0x00620101u, 0x00000201u, 0x00000201u};
    static const uint32_t bcrs[] = {1024u, 1024u, 0x00400010u, 0x00100040u};
    static const uint32_t ends[] = {0x30000001u, 0x30620101u, 0x20000201u, 0x20000201u};
    for (int i = 0; i < 4; i++) {
        bothBitsDreq(modes[i], bcrs[i]);
        P("FORCED both bits, mode %08x bcr=%08x held=%d chcr=%08x madr=%08x\n", modes[i], bcrs[i], bpHeld, bpChcr,
          bpMadr);
        cester_assert_int_eq(0, bpHeld);
        cester_assert_uint_eq(ends[i], bpChcr);
        // A burst without chopping leaves MADR alone.
        cester_assert_uint_eq(modes[i] == 1 ? 0u : 0x1000u, bpMadr);
    }
)

// ---- stopping a list never cuts a node ----

// Over a sweep of stop delays, the last word GPUSTAT shows is always a node
// boundary, never an interior word. The sweep starts with stops inside the list
// and ends with lists that had time to complete.
CESTER_MAYBE_TEST(stop_at_node_boundary, dma_edges,
    stopList(5, 15, 16);
    P("STOP chain15 bad=%d cut=%d mid=%d end=%d last=%u..%u\n", stopBad, stopCut, stopMid, stopEnd, stopLow, stopHigh);
    cester_assert_int_eq(0, stopBad);
    cester_assert_uint_ne(0, stopLow); /* every run sent something */
    cester_assert_int_ne(0, stopMid);
    cester_assert_int_ne(0, stopEnd);
)

CESTER_MAYBE_TEST(stop_at_node_boundary_wide, dma_edges,
    stopList(5, 64, 128);
    P("STOP long64 bad=%d cut=%d mid=%d end=%d last=%u..%u\n", stopBad, stopCut, stopMid, stopEnd, stopLow, stopHigh);
    cester_assert_int_eq(0, stopBad);
    cester_assert_uint_ne(0, stopLow); /* every run sent something */
    cester_assert_int_ne(0, stopMid);
    cester_assert_int_ne(0, stopEnd);
)

// Stopping with 0 overwrites RAM on some delays: BCR words for a list, 10000h
// with BCR=0, one block in sync mode 1. Clearing only bit 24 never does.
CESTER_MAYBE_TEST(stop_with_zero_writes_ram, dma_edges,
    stopValue(0x01000401u, 0, 20, 256, 160);
    P("STOPVAL 0 bcr=20 hits=%d wronglen=%d wrongat=%d words=%u\n", svHits, svWrongLen, svWrongAt, svWords);
    cester_assert_int_ne(0, svHits);
    cester_assert_int_eq(0, svWrongLen);
    cester_assert_int_eq(0, svWrongAt);
)

CESTER_MAYBE_TEST(stop_with_zero_bcr_zero, dma_edges,
    stopValue(0x01000401u, 0, 0, SV_WORDS, 48);
    P("STOPVAL 0 bcr=0 hits=%d wronglen=%d wrongat=%d words=%u\n", svHits, svWrongLen, svWrongAt, svWords);
    cester_assert_int_ne(0, svHits);
    cester_assert_int_eq(0, svWrongLen);
    cester_assert_int_eq(0, svWrongAt);
)

// The blocks send GP0(E1h) and GP0(0Fh) words, both harmless.
CESTER_MAYBE_TEST(stop_slice_with_zero, dma_edges,
    stopValue(0x01000201u, 0, 0x000a0008u, 256, 160);
    P("STOPVAL slice 0 hits=%d wronglen=%d wrongat=%d words=%u\n", svHits, svWrongLen, svWrongAt, svWords);
    cester_assert_int_ne(0, svHits);
    cester_assert_int_eq(0, svWrongLen);
    cester_assert_int_eq(0, svWrongAt);
    stopValue(0x01000201u, 0x201, 0x000a0008u, 256, 160);
    P("STOPVAL slice 201 hits=%d mid=%d\n", svHits, svMid);
    cester_assert_int_ne(0, svMid);
    cester_assert_int_eq(0, svHits);
)

CESTER_MAYBE_TEST(stop_mdec_in, dma_edges,
    stopValueOn(0, 0, 0x00080004u, 100);
    P("STOPVAL mdec 0 hits=%d wronglen=%d wrongat=%d\n", svHits, svWrongLen, svWrongAt);
    cester_assert_int_ne(0, svHits);
    cester_assert_int_eq(0, svWrongLen);
    cester_assert_int_eq(0, svWrongAt);
    stopValueOn(0, 0x201, 0x00080004u, 100);
    P("STOPVAL mdec 201 hits=%d mid=%d\n", svHits, svMid);
    cester_assert_int_ne(0, svMid);
    cester_assert_int_eq(0, svHits);
)

// The SPU takes a block now and then, so few delays land on one that begins.
CESTER_MAYBE_TEST(stop_spu, dma_edges,
    stopValueOn(4, 0, 0x00200004u, 1500);
    P("STOPVAL spu 0 hits=%d wronglen=%d wrongat=%d\n", svHits, svWrongLen, svWrongAt);
    cester_assert_int_ne(0, svHits);
    cester_assert_int_eq(0, svWrongLen);
    cester_assert_int_eq(0, svWrongAt);
    stopValueOn(4, 0x201, 0x00200004u, 1500);
    P("STOPVAL spu 201 hits=%d mid=%d\n", svHits, svMid);
    cester_assert_int_ne(0, svMid);
    cester_assert_int_eq(0, svHits);
)

CESTER_MAYBE_TEST(stop_keeping_mode_leaves_ram, dma_edges,
    stopValue(0x01000401u, 0x401, 20, 256, 160);
    P("STOPVAL 401 bcr=20 hits=%d mid=%d\n", svHits, svMid);
    cester_assert_int_ne(0, svMid);
    cester_assert_int_eq(0, svHits);
)

// Where a stop leaves D2_MADR, the list can go on: writing CHCR alone sends the
// rest. No node is lost and none is sent twice.
CESTER_MAYBE_TEST(stopped_list_goes_on, dma_edges,
    restartList(200, 4);
    P("RESTART stops inside the list=%d, wrong address=%d, wrong at the stop=%d, wrong at the end=%d\n", rsMid, rsBadMadr,
      rsBadStop, rsBadEnd);
    cester_assert_int_gt(rsMid, 50);
    cester_assert_int_eq(0, rsBadMadr);
    cester_assert_int_eq(0, rsBadStop);
    cester_assert_int_eq(0, rsBadEnd);
)

// While the GPU does not ask for data, bit 28 sends one node, and bits 28 and
// 29 together send the whole list. Bit 28 is clear at the end in both cases.
CESTER_MAYBE_TEST(forced_list, dma_edges,
    int none = forcedList(0x01000401u);
    P("FLIST 01000401 nodes=%d last=%d chcr=%08x\n", none, flSeen, flChcr);
    cester_assert_int_eq(0, none);
    cester_assert_uint_eq(0u, flSeen);
    cester_assert_uint_eq(0x01000401u, flChcr);
    int one = forcedList(0x11000401u);
    P("FLIST 11000401 nodes=%d last=%d chcr=%08x\n", one, flSeen, flChcr);
    cester_assert_int_eq(1, one);
    cester_assert_uint_eq(1u, flSeen);
    cester_assert_uint_eq(0x01000401u, flChcr);
    int all = forcedList(0x31000401u);
    P("FLIST 31000401 nodes=%d last=%d chcr=%08x\n", all, flSeen, flChcr);
    cester_assert_int_eq(4, all);
    cester_assert_uint_eq(4u, flSeen);
    cester_assert_uint_eq(0x20000401u, flChcr);
)

// ---- CD-ROM transfer rate (timing; hardware only) ----

// The rate depends on DEV5 and COM_DELAY together. With bit 29 of DEV5 set
// (DMA timing override) both COM_DELAY values here give the same rate. Chopped into one word and 16
// cycles for the CPU, a word takes about 21 cycles more.
CESTER_MAYBE_TEST(cd_rate, dma_edges,
    static const struct { uint32_t dev5, com, chcr, rate10; } arms[] = {
        { 0x00020843u, 0x00031125u, 0x11000000u, 244 }, /* set by the BIOS on boot */
        { 0x00020943u, 0x00031125u, 0x11000000u, 404 },
        { 0x00020943u, 0x0000132cu, 0x11000000u, 682 }, /* set by the BIOS for a sector */
        { 0x00020943u, 0x00001323u, 0x11000000u, 320 }, /* CdGetSector of Sony's library */
        { 0x21020843u, 0x00001325u, 0x11000000u, 122 }, /* CdGetSector2, not chopped */
        { 0x21020843u, 0x00031125u, 0x11000000u, 122 },
        { 0x21020843u, 0x00001325u, 0x11400100u, 334 }, /* CdGetSector2 */
    };
    for (unsigned k = 0; k < sizeof(arms) / sizeof(arms[0]); k++) {
        uint32_t rate = cdRate(arms[k].dev5, arms[k].com, arms[k].chcr);
        P("CDRATE DEV5=%08x COM=%08x CHCR=%08x: 256 words %d..%d, 512 words %d..%d, %d.%d per word\n", arms[k].dev5,
          arms[k].com, arms[k].chcr, s_cdMin[0], s_cdMax[0], s_cdMin[1], s_cdMax[1], rate / 10, rate % 10);
        cester_assert_uint_ge(rate, arms[k].rate10 - 5);
        cester_assert_uint_le(rate, arms[k].rate10 + 5);
    }
)

// ---- CPU work during a DMA6 burst (timing; hardware only) ----

// Cached ALU, COP0 and GTE work run through a DMA6 burst with no stall; a
// consumed RAM load, and the fifth store into the 4-entry write queue, stall
// the CPU until the transfer ends (about 4096 extra cycles).
CESTER_MAYBE_TEST(cpu_free_vs_stall, dma_edges,
    uint32_t alu_a = best(wAlu, 0), alu_d = best(wAlu, 1);
    uint32_t c0_a = best(wCop0, 0), c0_d = best(wCop0, 1);
    uint32_t gte_a = best(wGte, 0), gte_d = best(wGte, 1);
    uint32_t ld_a = best(wLoadUse, 0), ld_d = best(wLoadUse, 1);
    uint32_t lu_a = best(wLoadNoUse, 0), lu_d = best(wLoadNoUse, 1);
    uint32_t s4_a = best(wStore4, 0), s4_d = best(wStore4, 1);
    uint32_t s5_a = best(wStore5, 0), s5_d = best(wStore5, 1);
    P("CPU alu %u/%u cop0 %u/%u gte %u/%u loaduse %u/%u loadnouse %u/%u st4 %u/%u st5 %u/%u (alone/dma)\n", alu_a,
      alu_d, c0_a, c0_d, gte_a, gte_d, ld_a, ld_d, lu_a, lu_d, s4_a, s4_d, s5_a, s5_d);
    cester_assert_int_eq(1, alu_d <= alu_a + 64);   /* ALU runs freely */
    cester_assert_int_eq(1, c0_d <= c0_a + 64);     /* COP0 runs freely */
    cester_assert_int_eq(1, gte_d <= gte_a + 64);   /* GTE runs freely */
    cester_assert_int_eq(1, s4_d <= s4_a + 64);     /* 4 stores fit the queue */
    cester_assert_int_eq(1, lu_d <= lu_a + 64);     /* a load whose value is unread does not stall */
    cester_assert_int_eq(1, ld_d >= ld_a + 2000);   /* reading the loaded value stalls */
    cester_assert_int_eq(1, s5_d >= s5_a + 2000);   /* the 5th store stalls */
)
