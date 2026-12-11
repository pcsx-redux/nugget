/*
 * ADPCM flag byte 0x07 (loop start + end + repeat) and its neighbours.
 *
 * psx-spx reads bit 2 (loop start) as independent of the bit 0-1 end code, so a
 * block flagged 0x07 would latch the repeat address to itself and then repeat,
 * looping on that one block. An emulator that only repeats when the whole flag
 * byte is exactly 3 mutes it instead.
 *
 * Each case uploads four blocks, keys voice 1 on, waits for ENDX to latch (the
 * end block was reached), lets the voice run for many more block periods, then
 * reads ENVX and the repeat address. ENVX 0 means the voice was released by an
 * end-without-repeat; a sustained ENVX means it is still repeating. The repeat
 * address says which block the loop start latched to.
 *
 * Cases C and D are the controls: a plain 0x04 ... 0x03 loop must stay audible,
 * and a plain 0x04 ... 0x01 one-shot must go to ENVX 0. If either control reads
 * the wrong way, the other rows prove nothing.
 */

#include <stdint.h>

#include "common/hardware/dma.h"
#include "common/hardware/hwregs.h"
#include "common/hardware/pcsxhw.h"
#include "common/hardware/spu.h"
#include "common/syscalls/syscalls.h"

#define SPU_ENDX_LOW (*(volatile uint16_t *)0x1f801d9c)
#define SPU_UPLOAD_ADDR 0x1080u
#define BASE_UNITS (SPU_UPLOAD_ADDR >> 3)

static uint8_t s_upload[128] __attribute__((aligned(4)));

#include "../spu-dma-write.h"

/* Block 0 decodes to a constant positive level, the others to a ramp, so any
   later capture of voice 1 can tell which block is playing. Filter 0, shift 4. */
static const uint8_t kPositive[14] = {0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77,
                                      0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77};
static const uint8_t kRamp[14] = {0x10, 0x32, 0x54, 0x76, 0x56, 0x34, 0x12,
                                  0xe0, 0xcd, 0xab, 0x89, 0xa9, 0xcb, 0xed};

struct Case {
    const char *name;
    uint8_t flags[4];
    int playing;          /* silicon: still sounding after the end block */
    uint16_t repeatBlock; /* silicon: block the repeat address latched to */
};

/* Expectations measured on SCPH-7001 and SCPH-1001: only bits 0-1 of the flag
   byte choose repeat or mute, bit 2 latches the loop start on its own, and
   bits 3-7 are ignored. */
static const struct Case kCases[] = {
    {"A_0x07_alone", {0x07, 0x00, 0x00, 0x01}, 1, 0},
    {"B_0x07_after_0x04", {0x04, 0x07, 0x00, 0x01}, 1, 1},
    {"C_ctrl_loop_0x03", {0x04, 0x00, 0x00, 0x03}, 1, 0},
    {"D_ctrl_mute_0x01", {0x04, 0x00, 0x00, 0x01}, 0, 0},
    {"E_0x0b_bit3", {0x04, 0x0b, 0x00, 0x01}, 1, 0},
    {"F_0x05_start_mute", {0x04, 0x05, 0x00, 0x03}, 0, 1},
    {"G_0x83_bit7", {0x04, 0x83, 0x00, 0x01}, 1, 0},
};

static int s_failures;

static void spu_init(void) {
    DPCR |= 0x000b0000;
    SPU_CTRL = 0;
    for (volatile int i = 0; i < 60; i++);
    SPU_RAM_DTC = 4;
    for (volatile int i = 0; i < 60; i++);
    SPU_VOL_MAIN_LEFT = 0;
    SPU_VOL_MAIN_RIGHT = 0;
    SPU_KEY_OFF_LOW = 0xffff;
    SPU_KEY_OFF_HIGH = 0xffff;
    for (volatile int i = 0; i < 60; i++);
    SPU_CTRL = 0x8000;
    for (volatile int i = 0; i < 60; i++);
}

static void run_case(const struct Case *c) {
    SPU_KEY_OFF_LOW = 0xffff;
    SPU_KEY_OFF_HIGH = 0xffff;
    for (volatile int i = 0; i < 200000; i++);

    for (int b = 0; b < 4; b++) {
        uint8_t *p = &s_upload[b * 16];
        p[0] = 0x04;
        p[1] = c->flags[b];
        const uint8_t *payload = b == 0 ? kPositive : kRamp;
        for (int i = 0; i < 14; i++) p[2 + i] = payload[i];
    }
    for (int i = 64; i < 128; i++) s_upload[i] = 0x00;
    spu_dma_write(SPU_UPLOAD_ADDR, s_upload, 128);

    SPU_VOICES[1].sampleStartAddr = BASE_UNITS;
    /* A repeat address no case can latch, so a readback that kept it means no
       loop-start bit was honoured. Key-on alone does not set it. */
    SPU_VOICES[1].sampleRepeatAddr = 0x0400;
    SPU_VOICES[1].sampleRate = 0x1000;
    SPU_VOICES[1].adsrLo = 0x000f;
    SPU_VOICES[1].adsrHi = 0x80ff;
    SPU_VOICES[1].volumeLeft = 0x3fff;
    SPU_VOICES[1].volumeRight = 0x3fff;

    SPU_CTRL = 0x8000 | 0x4000;
    for (volatile int i = 0; i < 60; i++);
    SPU_KEY_ON_LOW = 1u << 1;
    SPU_KEY_ON_HIGH = 0;

    /* Key-on clears ENDX for voice 1 a few samples in; wait that out first so a
       stale bit from the previous case cannot pass the latch poll below. */
    for (volatile int i = 0; i < 2000; i++);

    int spins = 0;
    while (spins < 20000 && !(SPU_ENDX_LOW & 2)) {
        for (volatile int i = 0; i < 2000; i++);
        spins++;
    }
    const int latched = (SPU_ENDX_LOW & 2) != 0;

    uint16_t envx[4];
    uint16_t rep[4];
    for (int s = 0; s < 4; s++) {
        /* About 10 ms per step, so ~15 block periods at pitch 0x1000. */
        for (volatile int i = 0; i < 60000; i++);
        envx[s] = SPU_VOICES[1].currentVolume & 0xffff;
        rep[s] = SPU_VOICES[1].sampleRepeatAddr & 0xffff;
    }

    const char *verdict = !latched ? "NO_ENDX" : (envx[3] == 0 ? "MUTED" : "PLAYING");
    const int ok = latched && ((envx[3] != 0) == c->playing) && rep[3] == BASE_UNITS + 2 * c->repeatBlock;
    if (!ok) s_failures++;
    ramsyscall_printf(
        "FLAG07 %s flags=%02x,%02x,%02x,%02x endx_latched=%d spins=%d envx=%04x,%04x,%04x,%04x "
        "repeat=%04x,%04x,%04x,%04x (block0=%04x block1=%04x) -> %s %s\n",
        c->name, c->flags[0], c->flags[1], c->flags[2], c->flags[3], latched, spins, envx[0], envx[1], envx[2],
        envx[3], rep[0], rep[1], rep[2], rep[3], BASE_UNITS, BASE_UNITS + 2, verdict, ok ? "ok" : "FAIL");

    SPU_KEY_OFF_LOW = 0xffff;
    SPU_KEY_OFF_HIGH = 0xffff;
}

int main() {
    ramsyscall_printf("FLAG07: start\n");
    spu_init();
    for (int pass = 0; pass < 2; pass++) {
        for (unsigned i = 0; i < sizeof(kCases) / sizeof(kCases[0]); i++) run_case(&kCases[i]);
    }
    ramsyscall_printf("FLAG07: %s (%d failures)\n", s_failures ? "FAILURE" : "PASS", s_failures);
    pcsx_exit(s_failures ? 1 : 0);
    return s_failures ? 1 : 0;
}
