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

// clang-format off

// Forward and Backward while playing CD-DA, at single speed, on the audio tracks
// of the test disc. The drive acknowledges with the stat it had, then drops the
// play bit from its stat and skips: it jumps, plays a handful of sectors at a
// quarter of the level, jumps again. About 2200 sectors a second forward and
// 2500 backward on a SCPH-9002, measured with GetlocP 100 ms apart. Every new
// Forward or Backward jumps straight away, so sending it again and again skips
// faster. Play with no parameter goes back to normal play where the head is.

CESTER_BODY(
    static uint8_t s_fwdCauses[64];
    static uint8_t s_fwdResponses[64 * 8];
    static unsigned s_fwdCount;

    static uint8_t fwdCommand(uint8_t command, uint8_t response[16], uint8_t* size) {
        CDROM_REG0 = 0;
        CDROM_REG1 = command;
        waitCDRomIRQ();
        uint8_t cause = ackCDRomCause();
        *size = readResponse(response);
        return cause;
    }

    // Absolute position from GetlocP as an LBA, or 0xffffffff when it did not acknowledge.
    static uint32_t fwdGetLocP(uint8_t* track) {
        uint8_t response[16];
        uint8_t size;
        uint8_t cause = fwdCommand(CDL_GETLOCP, response, &size);
        if ((cause != 3) || (size != 8)) {
            *track = 0;
            return 0xffffffff;
        }
        *track = response[0];
        return MSF2LBA(btoi(response[5]), btoi(response[6]), btoi(response[7]));
    }

    // Spins until the clock reaches `target`, recording every CD-Rom interrupt on the way.
    static void fwdWaitUntil(uint32_t target) {
        while (updateTime() < target) {
            if ((IREG & IRQ_CDROM) == 0) continue;
            IREG &= ~IRQ_CDROM;
            uint8_t cause = ackCDRomCause();
            uint8_t response[16];
            uint8_t size = readResponse(response);
            if (s_fwdCount < 64) {
                s_fwdCauses[s_fwdCount] = cause;
                for (unsigned i = 0; i < 8; i++) s_fwdResponses[s_fwdCount * 8 + i] = i < size ? response[i] : 0;
            }
            s_fwdCount++;
        }
    }

    static int fwdStartPlaying(uint8_t mode, uint8_t m, uint8_t s) {
        if (!resetCDRom()) return 0;
        if (!setMode(mode)) return 0;
        if (!seekPTo(m, s, 0)) return 0;
        uint8_t response[16];
        uint8_t size;
        return fwdCommand(CDL_PLAY, response, &size) == 3;
    }

    static void fwdPause() {
        uint8_t response[16];
        uint8_t size;
        // Reports may still be in flight; the pause's own causes are what count.
        for (unsigned i = 0; i < 8; i++) {
            if (fwdCommand(CDL_PAUSE, response, &size) == 3) break;
        }
        uint32_t timeout = 2000000;
        while (waitCDRomIRQWithTimeout(&timeout)) {
            uint8_t cause = ackCDRomCause();
            readResponse(response);
            if (cause == 2) break;
            timeout = 2000000;
        }
    }

    static uint32_t s_fwdPos[24];
    static uint8_t s_fwdTrack[24];
    static unsigned s_fwdSamples;
    static uint8_t s_fwdAckCause[8];
    static uint8_t s_fwdAckStat[8];
    static uint8_t s_fwdAckSize[8];
    static uint8_t s_fwdResumeCause;
    static uint8_t s_fwdResumeStat;

    static void fwdSample() {
        if (s_fwdSamples >= 24) return;
        s_fwdPos[s_fwdSamples] = fwdGetLocP(&s_fwdTrack[s_fwdSamples]);
        s_fwdSamples++;
    }

    // Plays from m:s for a second and samples twice, 200 ms apart. Sends `command` `repeats`
    // times 200 ms apart, sampling every 100 ms, then samples every 100 ms `skipSamples` times.
    // Sends Play with no parameter and samples four times, 200 ms apart.
    static int fwdRun(uint8_t command, uint8_t m, uint8_t s, unsigned repeats, unsigned skipSamples) {
        s_fwdCount = 0;
        s_fwdSamples = 0;
        if (!fwdStartPlaying(0, m, s)) return 0;
        initializeTime();
        fwdWaitUntil(1000000);
        fwdSample();
        fwdWaitUntil(1200000);
        fwdSample();
        uint32_t t = 0;
        for (unsigned r = 0; r < repeats; r++) {
            uint8_t response[16];
            s_fwdAckCause[r] = fwdCommand(command, response, &s_fwdAckSize[r]);
            s_fwdAckStat[r] = response[0];
            t = updateTime();
            if (r + 1 < repeats) {
                fwdWaitUntil(t + 100000);
                fwdSample();
                fwdWaitUntil(t + 200000);
                fwdSample();
            }
        }
        for (unsigned i = 0; i < skipSamples; i++) {
            fwdWaitUntil(t + (i + 1) * 100000);
            fwdSample();
        }
        t = updateTime();
        uint8_t response[16];
        uint8_t size;
        s_fwdResumeCause = fwdCommand(CDL_PLAY, response, &size);
        s_fwdResumeStat = response[0];
        for (unsigned i = 0; i < 4; i++) {
            fwdWaitUntil(t + (i + 1) * 200000);
            fwdSample();
        }
        fwdPause();
        return 1;
    }

    static void fwdPrintRun(const char* what, unsigned repeats) {
        ramsyscall_printf("%s:", what);
        for (unsigned r = 0; r < repeats; r++) {
            ramsyscall_printf(" ack INT%i %02x", s_fwdAckCause[r], s_fwdAckStat[r]);
        }
        ramsyscall_printf(", resumed INT%i %02x, %i stray interrupts\n", s_fwdResumeCause, s_fwdResumeStat, s_fwdCount);
        for (unsigned i = 0; i < s_fwdSamples; i++) {
            ramsyscall_printf(" - sample %i: track %02x lba %i\n", i, s_fwdTrack[i], s_fwdPos[i]);
        }
    }

    // Moves the head for 1.2 s, with one command or with one every 50 ms. Returns the distance.
    static int32_t fwdSkipDistance(uint8_t command, uint8_t m, uint8_t s, int repeat) {
        s_fwdCount = 0;
        if (!fwdStartPlaying(0, m, s)) return 0;
        initializeTime();
        fwdWaitUntil(1000000);
        uint8_t track;
        uint32_t t0 = updateTime();
        uint32_t start = fwdGetLocP(&track);
        uint8_t response[16];
        uint8_t size;
        fwdCommand(command, response, &size);
        while (updateTime() < t0 + 1200000) {
            fwdWaitUntil(updateTime() + 50000);
            if (repeat) fwdCommand(command, response, &size);
        }
        uint32_t end = fwdGetLocP(&track);
        fwdPause();
        return (int32_t)end - (int32_t)start;
    }
)

CESTER_TEST(cdlForwardWhilePlaying, test_instance,
    int done = fwdRun(CDL_FORWARD, 0x70, 0x10, 1, 12);
    cester_assert_true(done);
    if (!done) return;
    fwdPrintRun("Forward while playing", 1);

    cester_assert_uint_eq(3, s_fwdAckCause[0]);
    cester_assert_uint_eq(0x82, s_fwdAckStat[0]);
    cester_assert_uint_eq(1, s_fwdAckSize[0]);
    cester_assert_uint_eq(3, s_fwdResumeCause);
    cester_assert_uint_eq(0x82, s_fwdResumeStat);
    cester_assert_uint_eq(0, s_fwdCount);
    cester_assert_uint_eq(18, s_fwdSamples);
    // Normal play before: 15 sectors in 200 ms.
    cester_assert_uint_ge(s_fwdPos[1] - s_fwdPos[0], 10);
    cester_assert_uint_le(s_fwdPos[1] - s_fwdPos[0], 20);
    // Skipping: a jump of about 190 sectors in nearly every 100 ms, so at least one in every
    // 200 ms; 2332 to 2626 sectors in 1.2 s on a SCPH-9002.
    for (unsigned i = 2; i < 14; i++) {
        cester_assert_int_ge((int32_t)(s_fwdPos[i] - s_fwdPos[i - 1]), 0);
        cester_assert_uint_ge(s_fwdTrack[i], s_fwdTrack[i - 1]);
    }
    for (unsigned i = 3; i < 14; i++) {
        cester_assert_int_ge((int32_t)(s_fwdPos[i] - s_fwdPos[i - 2]), 150);
    }
    cester_assert_int_ge((int32_t)(s_fwdPos[13] - s_fwdPos[1]), 2000);
    cester_assert_int_le((int32_t)(s_fwdPos[13] - s_fwdPos[1]), 3100);
    // Normal play again after Play, from where the head went.
    for (unsigned i = 14; i < 18; i++) {
        cester_assert_uint_ge(s_fwdPos[i] - s_fwdPos[i - 1], 10);
        cester_assert_uint_le(s_fwdPos[i] - s_fwdPos[i - 1], 20);
    }
)

CESTER_TEST(cdlBackwardWhilePlaying, test_instance,
    int done = fwdRun(CDL_BACKWARD, 0x71, 0x10, 1, 12);
    cester_assert_true(done);
    if (!done) return;
    fwdPrintRun("Backward while playing", 1);

    cester_assert_uint_eq(3, s_fwdAckCause[0]);
    cester_assert_uint_eq(0x82, s_fwdAckStat[0]);
    cester_assert_uint_eq(1, s_fwdAckSize[0]);
    cester_assert_uint_eq(3, s_fwdResumeCause);
    cester_assert_uint_eq(0x82, s_fwdResumeStat);
    cester_assert_uint_eq(0, s_fwdCount);
    cester_assert_uint_eq(18, s_fwdSamples);
    cester_assert_uint_ge(s_fwdPos[1] - s_fwdPos[0], 10);
    cester_assert_uint_le(s_fwdPos[1] - s_fwdPos[0], 20);
    // 2971 and 3165 sectors back in 1.2 s on a SCPH-9002.
    for (unsigned i = 2; i < 14; i++) {
        cester_assert_int_le((int32_t)(s_fwdPos[i] - s_fwdPos[i - 1]), 0);
        cester_assert_uint_le(s_fwdTrack[i], s_fwdTrack[i - 1]);
    }
    for (unsigned i = 3; i < 14; i++) {
        cester_assert_int_le((int32_t)(s_fwdPos[i] - s_fwdPos[i - 2]), -150);
    }
    cester_assert_int_le((int32_t)(s_fwdPos[13] - s_fwdPos[1]), -2600);
    cester_assert_int_ge((int32_t)(s_fwdPos[13] - s_fwdPos[1]), -3600);
    for (unsigned i = 14; i < 18; i++) {
        cester_assert_uint_ge(s_fwdPos[i] - s_fwdPos[i - 1], 10);
        cester_assert_uint_le(s_fwdPos[i] - s_fwdPos[i - 1], 20);
    }
)

// While skipping, the stat has no play bit, and another Forward or Backward is still taken.
CESTER_TEST(cdlForwardRepeatedWhilePlaying, test_instance,
    int done = fwdRun(CDL_FORWARD, 0x70, 0x10, 5, 6);
    cester_assert_true(done);
    if (!done) return;
    fwdPrintRun("Forward x5 while playing", 5);

    cester_assert_uint_eq(3, s_fwdAckCause[0]);
    cester_assert_uint_eq(0x82, s_fwdAckStat[0]);
    for (unsigned r = 1; r < 5; r++) {
        cester_assert_uint_eq(3, s_fwdAckCause[r]);
        cester_assert_uint_eq(0x02, s_fwdAckStat[r]);
        cester_assert_uint_eq(1, s_fwdAckSize[r]);
    }
    cester_assert_uint_eq(3, s_fwdResumeCause);
    cester_assert_uint_eq(0x82, s_fwdResumeStat);
    cester_assert_uint_eq(0, s_fwdCount);
)

CESTER_TEST(cdlBackwardRepeatedWhilePlaying, test_instance,
    int done = fwdRun(CDL_BACKWARD, 0x71, 0x20, 5, 6);
    cester_assert_true(done);
    if (!done) return;
    fwdPrintRun("Backward x5 while playing", 5);

    cester_assert_uint_eq(3, s_fwdAckCause[0]);
    cester_assert_uint_eq(0x82, s_fwdAckStat[0]);
    for (unsigned r = 1; r < 5; r++) {
        cester_assert_uint_eq(3, s_fwdAckCause[r]);
        cester_assert_uint_eq(0x02, s_fwdAckStat[r]);
        cester_assert_uint_eq(1, s_fwdAckSize[r]);
    }
    cester_assert_uint_eq(3, s_fwdResumeCause);
    cester_assert_uint_eq(0x82, s_fwdResumeStat);
    cester_assert_uint_eq(0, s_fwdCount);
)

// One command every 50 ms skips about 1.6 times as far as a single one (SCPH-9002: forward
// 2849 vs 4365, backward 3224 vs 4897, in 1.2 s).
CESTER_TEST(cdlForwardRepeatedIsFaster, test_instance,
    int32_t once = fwdSkipDistance(CDL_FORWARD, 0x70, 0x10, 0);
    int32_t often = fwdSkipDistance(CDL_FORWARD, 0x70, 0x10, 1);
    ramsyscall_printf("Forward in 1.2 s: %i sectors with one command, %i with one every 50 ms\n", once, often);
    cester_assert_int_ge(once, 2200);
    cester_assert_int_ge(often * 10, once * 13);
)

CESTER_TEST(cdlBackwardRepeatedIsFaster, test_instance,
    int32_t once = -fwdSkipDistance(CDL_BACKWARD, 0x71, 0x15, 0);
    int32_t often = -fwdSkipDistance(CDL_BACKWARD, 0x71, 0x15, 1);
    ramsyscall_printf("Backward in 1.2 s: %i sectors with one command, %i with one every 50 ms\n", once, often);
    cester_assert_int_ge(once, 2600);
    cester_assert_int_ge(often * 10, once * 13);
)

// Right after Play's acknowledge, before audio has started, the drive refuses.
CESTER_TEST(cdlForwardRightAfterPlay, test_instance,
    s_fwdCount = 0;
    int done = fwdStartPlaying(0, 0x70, 0x10);
    cester_assert_true(done);
    if (!done) return;
    initializeTime();
    uint8_t response[16];
    uint8_t size;
    uint8_t cause = fwdCommand(CDL_FORWARD, response, &size);
    fwdWaitUntil(updateTime() + 300000);
    fwdPause();
    ramsyscall_printf("Forward right after Play: INT%i, %i bytes: %02x %02x\n", cause, size, response[0], response[1]);
    cester_assert_uint_eq(5, cause);
    cester_assert_uint_eq(2, size);
    cester_assert_uint_eq(0x03, response[0]);
    cester_assert_uint_eq(0x80, response[1]);
    cester_assert_uint_eq(0, s_fwdCount);
)

// With reports on, every sector played between two jumps sends one at once, with no play bit
// in its stat: absolute time on an even absolute frame, relative time on an odd one. The peak
// is a quarter of normal play's 0x619b.
CESTER_TEST(cdlForwardWithReport, test_instance,
    s_fwdCount = 0;
    int done = fwdStartPlaying(4, 0x70, 0x10);
    cester_assert_true(done);
    if (!done) return;
    initializeTime();
    fwdWaitUntil(1000000);
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_FORWARD;
    // The acknowledge may land behind a report.
    uint8_t ackCause = 0;
    for (unsigned i = 0; i < 4; i++) {
        waitCDRomIRQ();
        uint8_t cause = ackCDRomCause();
        discardResponse();
        if (cause != 1) {
            ackCause = cause;
            break;
        }
    }
    s_fwdCount = 0;
    fwdWaitUntil(updateTime() + 1000000);
    fwdPause();
    unsigned count = s_fwdCount < 64 ? s_fwdCount : 64;
    ramsyscall_printf("Forward with report: ack INT%i, then %i interrupts\n", ackCause, s_fwdCount);
    for (unsigned i = 0; i < count; i++) {
        const uint8_t* r = s_fwdResponses + i * 8;
        ramsyscall_printf(" - INT%i: %02x %02x %02x %02x %02x %02x %02x %02x\n", s_fwdCauses[i], r[0], r[1], r[2],
            r[3], r[4], r[5], r[6], r[7]);
    }
    cester_assert_uint_eq(3, ackCause);
    // 44, 60 and 61 on a SCPH-9002.
    cester_assert_uint_ge(s_fwdCount, 30);
    cester_assert_uint_le(s_fwdCount, 75);
    unsigned absolute = 0;
    for (unsigned i = 0; i < count; i++) {
        const uint8_t* r = s_fwdResponses + i * 8;
        cester_assert_uint_eq(1, s_fwdCauses[i]);
        cester_assert_uint_eq(0x02, r[0]);
        if ((r[4] & 0x80) == 0) {
            absolute++;
            cester_assert_uint_eq(0, (btoi(r[5]) & 1));
        }
        uint16_t peak = ((r[7] << 8) | r[6]) & 0x7fff;
        cester_assert_uint_ge(peak, 0x1800);
        cester_assert_uint_le(peak, 0x1870);
    }
    cester_assert_uint_ge(absolute * 4, count);
    cester_assert_uint_le(absolute * 4, count * 3);
)

// The audio itself is a quarter of its normal level while skipping: 5772 to 5787 on a
// SCPH-9002 at unity ATV, against 23098 before the Forward.
CESTER_TEST(cdlForwardAudioLevel, test_instance,
    static const uint8_t atv[4] = {0x80, 0x00, 0x80, 0x00};
    int ok = cddaAudioSetup(atv, 1) && setMode(0) && seekPTo(0x70, 0x40, 0);
    cester_assert_true(ok);
    if (!ok) return;
    uint8_t response[16];
    uint8_t size;
    fwdCommand(CDL_PLAY, response, &size);
    initializeTime();
    while (updateTime() < 1500000u);
    unsigned changes;
    cddaSpuDma(0x000, s_cddaCapture, 0x800, 1);
    int before = cddaBufferPeak(&changes);
    fwdCommand(CDL_FORWARD, response, &size);
    int during[16];
    for (unsigned i = 0; i < 16; i++) {
        initializeTime();
        while (updateTime() < 7000u);
        cddaSpuDma(0x000, s_cddaCapture, 0x800, 1);
        during[i] = cddaBufferPeak(&changes);
    }
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_PAUSE;
    cddaWaitPauseComplete();
    ramsyscall_printf("Audio level before Forward %i, during:", before);
    for (unsigned i = 0; i < 16; i++) ramsyscall_printf(" %i", during[i]);
    ramsyscall_printf("\n");
    cester_assert_int_ge(before, 22800);
    cester_assert_int_le(before, 23400);
    // The first capture can still hold audio from before the skip.
    for (unsigned i = 4; i < 16; i++) {
        cester_assert_int_ge(during[i], 5600);
        cester_assert_int_le(during[i], 5950);
    }
)

// Forward past the end of the disc: an end cause with the spindle still on, then the motor
// stops (SCPH-9002: INT4 387 ms after the Forward, stat 00 from about 600 ms).
CESTER_TEST(cdlForwardToTheEnd, test_instance,
    s_fwdCount = 0;
    int done = fwdStartPlaying(0, 0x71, 0x15);
    cester_assert_true(done);
    if (!done) return;
    initializeTime();
    fwdWaitUntil(1000000);
    uint8_t response[16];
    uint8_t size;
    fwdCommand(CDL_FORWARD, response, &size);
    uint32_t t0 = updateTime();
    uint32_t timeout = 2000000;
    int gotIRQ = waitCDRomIRQWithTimeout(&timeout);
    uint32_t endTime = timeout - t0;
    uint8_t cause = ackCDRomCause();
    size = readResponse(response);
    fwdWaitUntil(t0 + 1500000);
    uint8_t nop[16];
    uint8_t nopSize;
    uint8_t nopCause = fwdCommand(CDL_NOP, nop, &nopSize);
    ramsyscall_printf("Forward to the end: INT%i %02x after %ius, then Nop INT%i %02x\n", cause, response[0], endTime,
        nopCause, nop[0]);
    cester_assert_true(gotIRQ);
    cester_assert_uint_eq(4, cause);
    cester_assert_uint_eq(1, size);
    cester_assert_uint_eq(0x02, response[0]);
    cester_assert_uint_ge(endTime, 100000);
    cester_assert_uint_le(endTime, 1000000);
    cester_assert_uint_eq(0, s_fwdCount);
    cester_assert_uint_eq(3, nopCause);
    cester_assert_uint_eq(0x00, nop[0]);
)
