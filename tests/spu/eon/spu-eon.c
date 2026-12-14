/*
 * Does EON (1F801D98h/1F801D9Ah) clear itself when a voice's sample ends?
 *
 * Voice 0 plays a short one-shot sample (last block flag 01h: end + mute).
 * EON0 bit 0 is read back after writing it, mid-note, after the sample ends
 * (ENDX bit 0 set, ENVX 0), after a key-off, and again on a second key-on that
 * does not rewrite EON. Whether the voice feeds the reverb is measured by the
 * reverb writing the input into a zeroed work area: vIIR=7FFFh, vLIN=vRIN=7FFFh,
 * every other volume 0, so only the voice input can make a cell nonzero.
 *
 * Output: "EON9 <phase> eon=<hex> endx=<hex> envx=<hex>" and
 *         "EON9 WET <arm> nonzero=<n>" per arm.
 */

#include <stdint.h>

#include "common/hardware/counters.h"
#include "common/hardware/dma.h"
#include "common/hardware/hwregs.h"
#include "common/hardware/pcsxhw.h"
#include "common/hardware/spu.h"
#include "common/syscalls/syscalls.h"

#include "../spu-dma-write.h"

#define SAMPLE_ADDR 0x1000u
#define AREA 0x7C000u
#define AREA_SIZE 0x4000u
#define SLACK 0x100u
#define TICKS_PER_STEP 192u
#define ENDX_LOW HW_U16(0x1f801d9c)

static uint8_t s_sample[64] __attribute__((aligned(4)));
static uint8_t s_buf[AREA_SIZE + SLACK] __attribute__((aligned(4)));

static void wait_status(uint16_t mask, uint16_t value) {
    for (unsigned i = 0; i < 0x10000 && (SPU_STATUS & mask) != value; i++);
}

static void stop_transfer(void) {
    SPU_CTRL = SPU_CTRL & ~0x0030;
    wait_status(0x0030, 0);
}

static void read_area(void) {
    stop_transfer();
    SPU_RAM_DTA = AREA >> 3;
    SPU_CTRL = (SPU_CTRL & ~0x0030) | 0x0030;
    wait_status(0x0030, 0x0030);
    SBUS_DEV4_CTRL = (SBUS_DEV4_CTRL & 0xf0ffffff) | 0x22000000;
    DPCR = DPCR | (1 << 19);
    DMA_CTRL[DMA_SPU].MADR = (uint32_t)s_buf;
    DMA_CTRL[DMA_SPU].BCR = (((AREA_SIZE + SLACK) / 64) << 16) | 16;
    DMA_CTRL[DMA_SPU].CHCR = 0x01000200;
    for (unsigned i = 0; i < 0x100000 && (DMA_CTRL[DMA_SPU].CHCR & 0x01000000); i++);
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
static void wait_steps(uint32_t steps) {
    COUNTERS[2].value = 0;
    s_hi = 0;
    s_last = 0;
    while (now() < steps * TICKS_PER_STEP);
}

static void report(const char *phase) {
    ramsyscall_printf("EON9 %s eon=%04x%04x endx=%04x envx=%04x\n", phase, SPU_REVERB_EN_HIGH, SPU_REVERB_EN_LOW,
                      ENDX_LOW, SPU_VOICES[0].currentVolume);
}

static void zero_area(void) {
    for (uint32_t i = 0; i < AREA_SIZE; i++) s_buf[i] = 0;
    spu_dma_write(AREA, s_buf, AREA_SIZE);
}

static unsigned count_nonzero(void) {
    read_area();
    unsigned n = 0;
    const uint16_t *p = (const uint16_t *)s_buf;
    for (uint32_t i = 0; i < AREA_SIZE / 2; i++)
        if (p[i]) n++;
    return n;
}

static void setup_reverb(void) {
    volatile uint16_t *rev = (volatile uint16_t *)SPU_REVERB;
    for (int i = 0; i < 32; i++) rev[i] = 0x0001;
    SPU_REVERB->dAPF1 = 0;
    SPU_REVERB->dAPF2 = 0;
    SPU_REVERB->vIIR = 0x7fff;
    SPU_REVERB->vCOMB1 = 0;
    SPU_REVERB->vCOMB2 = 0;
    SPU_REVERB->vCOMB3 = 0;
    SPU_REVERB->vCOMB4 = 0;
    SPU_REVERB->vWALL = 0;
    SPU_REVERB->vAPF1 = 0;
    SPU_REVERB->vAPF2 = 0;
    SPU_REVERB->mLSAME = 0x0100;
    SPU_REVERB->mRSAME = 0x0200;
    SPU_REVERB->vLIN = 0x7fff;
    SPU_REVERB->vRIN = 0x7fff;
    SPU_REVERB_ADDR = AREA >> 3;
}

/* One note with reverb writes on: zero the area, key on, run 'steps', stop. */
static void note(const char *arm, int keyOff) {
    SPU_CTRL = 0xc000;
    wait_status(0x003f, 0);
    zero_area();
    SPU_CTRL = 0xc080;
    wait_steps(4);
    SPU_KEY_ON_LOW = 1;
    wait_steps(40);
    report("mid");
    if (keyOff) {
        SPU_KEY_OFF_LOW = 1;
        wait_steps(40);
        report("keyoff");
    }
    wait_steps(1000);
    report("ended");
    SPU_CTRL = 0xc000;
    wait_status(0x003f, 0);
    ramsyscall_printf("EON9 WET %s nonzero=%u\n", arm, count_nonzero());
}

int main() {
    char rom[33];
    for (unsigned i = 0; i < 32; i++) rom[i] = *(volatile char *)(0xbfc7ff32 + i);
    rom[32] = 0;
    ramsyscall_printf("EON9 START rom=%s\n", rom);

    COUNTERS[2].mode = 0x0200;
    DPCR |= 0x000b0000;
    SPU_CTRL = 0;
    SPU_VOL_MAIN_LEFT = 0;
    SPU_VOL_MAIN_RIGHT = 0;
    SPU_REVERB_LEFT = 0;
    SPU_REVERB_RIGHT = 0;
    SPU_VOL_CD_LEFT = 0;
    SPU_VOL_CD_RIGHT = 0;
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
    wait_status(0x003f, 0);

    /* Four loud blocks, the last one end + mute. */
    uint32_t lfsr = 0x2468ace1u;
    for (unsigned b = 0; b < 4; b++) {
        uint8_t *blk = s_sample + b * 16;
        blk[0] = 0x00;
        blk[1] = (b == 3) ? 0x01 : 0x00;
        for (unsigned i = 2; i < 16; i++) {
            lfsr = lfsr * 1103515245u + 12345u;
            blk[i] = (uint8_t)(lfsr >> 16) | 0x77;
        }
    }
    spu_dma_write(SAMPLE_ADDR, s_sample, 64);
    SPU_VOICES[0].volumeLeft = 0x3fff;
    SPU_VOICES[0].volumeRight = 0x3fff;
    SPU_VOICES[0].sampleRate = 0x1000;
    SPU_VOICES[0].sampleStartAddr = SAMPLE_ADDR >> 3;
    SPU_VOICES[0].sampleRepeatAddr = SAMPLE_ADDR >> 3;
    SPU_VOICES[0].adsrLo = 0x000f;
    SPU_VOICES[0].adsrHi = 0x1fc0;
    setup_reverb();

    SPU_REVERB_EN_LOW = 0;
    report("eon0-written");
    note("eon0-control", 0);

    SPU_REVERB_EN_LOW = 1;
    report("eon1-written");
    note("first", 0);
    note("second-no-rewrite", 0);
    note("keyoff", 1);
    note("after-keyoff-no-rewrite", 0);

    SPU_CTRL = 0xc000;
    ramsyscall_printf("EON9 DONE\n");
    pcsx_exit(0);
    while (1);
    return 0;
}
