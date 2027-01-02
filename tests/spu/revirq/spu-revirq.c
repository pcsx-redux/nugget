/*
 * Which reverb work-area accesses raise SPU IRQ9.
 *
 * psx-spx says the reverb unit triggers the SPU interrupt when the IRQ address
 * lies in the work area, without saying which of its reads and writes count.
 *
 * Every reverb address register gets a distinct value, so each tap hits a given
 * address at a different point in the lap. Writing mBASE (1DA2) restarts the
 * work address, and the work address moves one halfword per 22.05 kHz step, so
 * a fire at timer tick t after that write was raised by the tap whose offset o
 * satisfies base + 2*n + o == IRQ address (mod work area size), n = steps
 * elapsed. Root counter 2 runs at sysclk/8, 192 ticks per step. Each fire is
 * acknowledged at once (SPUCNT.6 0 then 1), and its timestamp printed raw; the
 * tap identification is done off-line from these lines.
 *
 * Arms:
 *   W1, W2  master reverb enable (SPUCNT.7) set: reads and writes
 *   R       SPUCNT.7 clear: the work area is still read, never written
 *   S       IRQ address on the first unit of the work area
 *   O       IRQ address outside the work area: must not fire (negative control)
 *   V       a voice looping over the IRQ address: must fire (positive control)
 * Every voice is keyed on, silent, on a loop far from any IRQ address, so no
 * idle voice can sit on one.
 *
 * Measured on SCPH-7001 and SCPH-5501: W1, W2, R and S each show 28 bursts per
 * lap, one per access of the psx-spx reverb formula (20 reads, the [mXSAME-2]
 * and [mXDIFF-2] ones included, and 8 writes), with the write slots still
 * matching when SPUCNT.7 is clear. Each burst is several fires: the flag comes
 * back after every acknowledge for about one 44.1 kHz cycle.
 */

#include <stdint.h>

#include "common/hardware/counters.h"
#include "common/hardware/dma.h"
#include "common/hardware/hwregs.h"
#include "common/hardware/pcsxhw.h"
#include "common/hardware/spu.h"
#include "common/syscalls/syscalls.h"

#define SPU_CTRL_ENABLE 0x8000u
#define SPU_CTRL_UNMUTE 0x4000u
#define SPU_CTRL_REVERB 0x0080u
#define SPU_CTRL_IRQ_ENABLE 0x0040u
#define SPU_STATUS_IRQ_FLAG 0x0040u
#define IRQ9 0x0200u

#define SILENT_ADDR 0x1000u
#define VOICE_LOOP_ADDR 0x2000u
#define WORK_BASE 0x78000u
#define IRQ_IN_WORK 0x7c000u
#define IRQ_OUTSIDE 0x70000u

/* 2.1 laps of a 32 KiB work area: 16384 steps per lap, 192 ticks per step. */
#define WINDOW_TICKS (16384u * 192u * 21u / 10u)
#define MAX_EVENTS 200
/* A burst lasts about half a step; bursts one step apart leave a ~96 tick gap. */
#define CLUSTER_GAP 60u

static uint8_t s_blocks[64] __attribute__((aligned(4)));
static uint32_t s_events[MAX_EVENTS];
static uint16_t s_counts[MAX_EVENTS];

#include "tests/spu/spu-dma-write.h"

/* Register values, units of 8 bytes, all distinct and at least 0x10 units
   apart once the APF read taps (mXAPFn - dAPFn) are included. */
static const uint16_t kReverb[32] = {
    0x0020,                      /* dAPF1 */
    0x0010,                      /* dAPF2 */
    0,      0, 0, 0, 0, 0, 0, 0, /* volumes */
    0x0100,                      /* mLSAME */
    0x0180,                      /* mRSAME */
    0x0700,                      /* mLCOMB1 */
    0x0780,                      /* mRCOMB1 */
    0x0800,                      /* mLCOMB2 */
    0x0880,                      /* mRCOMB2 */
    0x0500,                      /* dLSAME */
    0x0580,                      /* dRSAME */
    0x0200,                      /* mLDIFF */
    0x0280,                      /* mRDIFF */
    0x0900,                      /* mLCOMB3 */
    0x0980,                      /* mRCOMB3 */
    0x0a00,                      /* mLCOMB4 */
    0x0a80,                      /* mRCOMB4 */
    0x0600,                      /* dLDIFF */
    0x0680,                      /* dRDIFF */
    0x0300,                      /* mLAPF1 */
    0x0380,                      /* mRAPF1 */
    0x0400,                      /* mLAPF2 */
    0x0480,                      /* mRAPF2 */
    0,      0,                   /* vLIN, vRIN */
};

static uint32_t s_hi;
static uint16_t s_last;

static inline uint32_t now(void) {
    uint16_t v = COUNTERS[2].value;
    if (v < s_last) s_hi += 0x10000u;
    s_last = v;
    return s_hi | v;
}

static void timer_restart(void) {
    COUNTERS[2].mode = 0x0200; /* sysclk/8, free running */
    COUNTERS[2].value = 0;
    s_hi = 0;
    s_last = 0;
}

static void voices_park(void) {
    for (int b = 0; b < 2; b++) {
        uint8_t *p = &s_blocks[b * 16];
        for (int i = 0; i < 16; i++) p[i] = 0;
        p[1] = b == 0 ? 0x04 : 0x03;
    }
    for (int i = 32; i < 64; i++) s_blocks[i] = 0;
    s_blocks[33] = 0x04;
    s_blocks[49] = 0x03;
    spu_dma_write(SILENT_ADDR, s_blocks, 32);
    spu_dma_write(VOICE_LOOP_ADDR, s_blocks + 32, 32);
    for (int v = 0; v < 24; v++) {
        SPU_VOICES[v].volumeLeft = 0;
        SPU_VOICES[v].volumeRight = 0;
        SPU_VOICES[v].sampleRate = 0x1000;
        SPU_VOICES[v].sampleStartAddr = SILENT_ADDR >> 3;
        SPU_VOICES[v].adsrLo = 0x000f;
        SPU_VOICES[v].adsrHi = 0x80ff;
    }
    SPU_KEY_ON_LOW = 0xffff;
    SPU_KEY_ON_HIGH = 0x00ff;
    for (volatile int i = 0; i < 20000; i++);
}

static int s_failures;

/* Bursts starting in one lap-long window. The taps come at multiples of 512
   steps, or up to 128 steps after one, so the window starts and ends 256 steps
   after one, where a few ticks of phase cannot move a tap across its edge. */
static int bursts_in_one_lap(int count) {
    const uint32_t lap = 16384u * 192u;
    int n = 0;
    for (int i = 0; i < count && i < MAX_EVENTS; i++)
        if (s_events[i] >= lap / 64 && s_events[i] < lap + lap / 64) n++;
    return n;
}

/* expectLap: bursts per lap the arm must show, or -1 for "at least one". */
static void run_arm(const char *name, uint32_t irqByteAddr, int reverbEnable, int voiceProbe, int expectLap) {
    uint16_t ctrl = SPU_CTRL_ENABLE | SPU_CTRL_UNMUTE | (reverbEnable ? SPU_CTRL_REVERB : 0);
    SPU_CTRL = ctrl;
    for (volatile int i = 0; i < 200; i++);

    if (voiceProbe) {
        SPU_VOICES[1].sampleStartAddr = VOICE_LOOP_ADDR >> 3;
        SPU_KEY_ON_LOW = 1u << 1;
        for (volatile int i = 0; i < 2000; i++);
    }

    volatile uint16_t *regs = (volatile uint16_t *)SPU_REVERB;
    for (int i = 0; i < 32; i++) regs[i] = kReverb[i];
    SPU_REVERB_LEFT = 0;
    SPU_REVERB_RIGHT = 0;
    SPU_IRQ_ADDR = (uint16_t)(irqByteAddr >> 3);
    IREG = ~IRQ9;

    /* Restart the work address and the timer back to back. */
    SPU_REVERB_ADDR = (uint16_t)(WORK_BASE >> 3);
    timer_restart();
    SPU_CTRL = ctrl | SPU_CTRL_IRQ_ENABLE;

    /* A match re-raises the flag right after every acknowledge for as long as
       it lasts, so fires come in bursts. A burst starts after a gap of more
       than CLUSTER_GAP ticks; its start time and fire count are recorded. */
    int count = 0;
    uint32_t total = 0;
    uint32_t t;
    uint32_t lastFire = 0;
    while ((t = now()) < WINDOW_TICKS) {
        if (SPU_STATUS & SPU_STATUS_IRQ_FLAG) {
            if (count == 0 || t - lastFire > CLUSTER_GAP) {
                if (count < MAX_EVENTS) {
                    s_events[count] = t;
                    s_counts[count] = 0;
                }
                count++;
            }
            if (count <= MAX_EVENTS) s_counts[count - 1]++;
            lastFire = t;
            total++;
            SPU_CTRL = ctrl;
            SPU_CTRL = ctrl | SPU_CTRL_IRQ_ENABLE;
        }
    }
    SPU_CTRL = ctrl;

    ramsyscall_printf("REVIRQ %s irq=%05x reverb7=%d voice=%d fires=%lu bursts=%d window=%lu\n", name,
                      (unsigned)irqByteAddr, reverbEnable, voiceProbe, total, count, (uint32_t)WINDOW_TICKS);
    const int perLap = bursts_in_one_lap(count);
    const int ok = expectLap < 0 ? count > 0 : perLap == expectLap;
    ramsyscall_printf("REVIRQ %s bursts-per-lap=%d expected=%d %s\n", name, perLap, expectLap, ok ? "ok" : "FAIL");
    if (!ok) s_failures++;
    if (count > MAX_EVENTS) count = MAX_EVENTS;
    for (int i = 0; i < count; i++)
        ramsyscall_printf("REVIRQ %s ev %d t=%lu n=%lu\n", name, i, s_events[i], s_counts[i]);

    if (voiceProbe) {
        SPU_VOICES[1].sampleStartAddr = SILENT_ADDR >> 3;
        SPU_KEY_ON_LOW = 1u << 1;
        for (volatile int i = 0; i < 2000; i++);
    }
}

int main() {
    ramsyscall_printf("REVIRQ: start\n");
    IMASK = IMASK & ~IRQ9;
    DPCR |= 0x000b0000;
    SPU_CTRL = 0;
    for (volatile int i = 0; i < 60; i++);
    SPU_RAM_DTC = 4;
    for (volatile int i = 0; i < 60; i++);
    SPU_VOL_MAIN_LEFT = 0;
    SPU_VOL_MAIN_RIGHT = 0;
    SPU_KEY_OFF_LOW = 0xffff;
    SPU_KEY_OFF_HIGH = 0xffff;
    SPU_IRQ_ADDR = 0;
    SPU_REVERB_EN_LOW = 0;
    SPU_REVERB_EN_HIGH = 0;
    for (volatile int i = 0; i < 60; i++);
    SPU_CTRL = SPU_CTRL_ENABLE;
    for (volatile int i = 0; i < 60; i++);
    voices_park();

    run_arm("O", IRQ_OUTSIDE, 1, 0, 0);
    run_arm("V", VOICE_LOOP_ADDR + 16, 1, 1, -1);
    run_arm("W1", IRQ_IN_WORK, 1, 0, 28);
    run_arm("R", IRQ_IN_WORK, 0, 0, 28);
    run_arm("S", WORK_BASE, 1, 0, 28);
    run_arm("W2", IRQ_IN_WORK, 1, 0, 28);

    ramsyscall_printf("REVIRQ: %s (%d failures)\n", s_failures ? "FAILURE" : "PASS", s_failures);
    pcsx_exit(s_failures ? 1 : 0);
    return s_failures ? 1 : 0;
}
