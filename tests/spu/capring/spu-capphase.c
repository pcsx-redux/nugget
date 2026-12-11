/*
 * Where is the capture ring's write pointer when SPUSTAT bit 11 flips?
 *
 * Measured: one half-lap after key-on, silicon has written 505 of 512 ring
 * samples and Redux ~250, off the same bit-11 edge. Whatever bit 11 marks, the
 * two platforms do not agree about where a lap begins - which matters because
 * the obvious harness fix ("read a full lap after key-on") assumes they do.
 *
 * The write pointer is not readable, so infer it. Drain the ring to all-zero
 * with the voice off, wait for a bit-11 edge, key on, wait a SHORT calibrated
 * delay, and read. The first nonzero index is where writing began - i.e. the
 * ring position at the edge. That is the phase, directly.
 *
 * Sweeping the delay turns one point into a trajectory: first should stay put
 * while last advances, and the rate at which last advances is the ring's write
 * rate in samples per CPU cycle. If first MOVES across the sweep, the edge is
 * not at a fixed ring position and that is itself the answer.
 *
 * One lap is 512 samples at 44100Hz = 11.61ms = ~393k cycles at 33.87MHz, so
 * the eighth-lap steps below are ~49k cycles each. Those constants are nominal;
 * the measurement does not depend on them being right, only on them being the
 * same on both platforms.
 *
 * Controls: the drained read must be all-zero before every point (printed, not
 * assumed), and the widest delay must show more written than the narrowest -
 * if the sweep does not move, the delay is not doing anything and no phase
 * number here is real.
 */

#include "capring-common.h"

#define EIGHTH_LAP 49000u

/* Makefile.capmin builds this with DEFINES=CAPMIN: a shorter drain, then the
   narrowest point three times and no sweep. */
#ifdef CAPMIN
#define PROBE "capmin"
#define DRAIN_CYCLES 300000
#else
#define PROBE "capphase"
#define DRAIN_CYCLES 1200000 /* > 2 laps keyed off, ring goes to zero */
#endif

static void init_spu(void) {
    DPCR |= 0x000b0000;
    SPU_CTRL = 0;
    SPU_VOL_MAIN_LEFT = 0;
    SPU_VOL_MAIN_RIGHT = 0;
    SPU_REVERB_LEFT = 0;
    SPU_REVERB_RIGHT = 0;
    SPU_KEY_OFF_LOW = 0xffff;
    SPU_KEY_OFF_HIGH = 0xffff;
    SPU_PITCH_MOD_LOW = 0;
    SPU_PITCH_MOD_HIGH = 0;
    SPU_NOISE_EN_LOW = 0;
    SPU_NOISE_EN_HIGH = 0;
    SPU_REVERB_EN_LOW = 0;
    SPU_REVERB_EN_HIGH = 0;
    SPU_REVERB_ADDR = 0xffff;
    SPU_RAM_DTC = 4;
    SPU_CTRL = 0x8000;
}

/* One sweep point. Returns nothing; prints everything, including the drained
   control, because a phase number taken over a dirty ring is meaningless. */
static void point(unsigned delayCycles, int eighths) {
    SPU_KEY_OFF_LOW = 0xffff;
    SPU_KEY_OFF_HIGH = 0xffff;
    busy_wait(DRAIN_CYCLES);

    spu_dma(CAPTURE_VOICE1, (uint32_t)s_cap, 1024, 1);
    int dirty = 0;
    for (int i = 0; i < 512; i++)
        if (s_cap[i]) dirty++;

    half_lap();
    SPU_VOICES[1].sampleRate = 0x1000;
    SPU_VOICES[1].sampleStartAddr = SPU_UPLOAD_ADDR >> 3;
    SPU_VOICES[1].sampleRepeatAddr = SPU_UPLOAD_ADDR >> 3;
    SPU_VOICES[1].adsrLo = 0x000f;
    SPU_VOICES[1].adsrHi = 0x1fc0;
    SPU_VOICES[1].volumeLeft = 0x3fff;
    SPU_VOICES[1].volumeRight = 0x3fff;
    SPU_KEY_OFF_LOW = 0;
    SPU_KEY_OFF_HIGH = 0;
    SPU_KEY_ON_LOW = 1u << 1;

    busy_wait(delayCycles);
    spu_dma(CAPTURE_VOICE1, (uint32_t)s_cap, 1024, 1);

    int nz = 0, first = -1, last = -1, runs = 0, prev = 0;
    for (int i = 0; i < 512; i++) {
        int v = s_cap[i] != 0;
        if (v) {
            nz++;
            if (first < 0) first = i;
            last = i;
        }
        if (v && !prev) runs++;
        prev = v;
    }
    ramsyscall_printf("OBS capphase eighths=%d delay=%6u dirtyBeforeKeyon=%3d nz=%3d first=%3d last=%3d runs=%d\n",
                      eighths, delayCycles, dirty, nz, first, last, runs);
    SPU_KEY_OFF_LOW = 0xffff;
    SPU_KEY_OFF_HIGH = 0xffff;
}

int main() {
    ramsyscall_printf("OBS " PROBE " start eighthlap=%u\n", EIGHTH_LAP);
    init_spu();
    for (int i = 0; i < 64; i++) s_upload[i] = kAdpcmSine[i];
    for (int i = 64; i < 128; i++) s_upload[i] = 0xaa;
    spu_dma(SPU_UPLOAD_ADDR, (uint32_t)s_upload, 128, 0);
    SPU_CTRL = 0x8000 | 0x4000;
    SPU_VOL_MAIN_LEFT = 0x3fff;
    SPU_VOL_MAIN_RIGHT = 0x3fff;

#ifdef CAPMIN
    for (int e = 0; e < 3; e++) point(EIGHTH_LAP, 1);
#else
    for (int e = 1; e <= 6; e++) point(EIGHTH_LAP * (unsigned)e, e);

    /* Repeat the narrowest point to show whether the phase is stable run to
       run, or wanders. Same delay as eighths=1 above. */
    point(EIGHTH_LAP, 1);
#endif

    ramsyscall_printf("OBS capphase done\n");
    pcsx_exit(0);
    PCexitBreak(0);
    return 0;
}
