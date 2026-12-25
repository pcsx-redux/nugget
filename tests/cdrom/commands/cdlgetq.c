/*

MIT License

Copyright (c) 2022 PCSX-Redux authors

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

CESTER_BODY(
    // GetQ for a point of ADR 1 in the lead-in. Collects up to two causes besides the acknowledge.
    static uint8_t s_getqCause[2];
    static uint8_t s_getqSize[2];
    static uint32_t s_getqTime[2];
    static uint8_t s_getqResponse[2][16];

    static int getqRun(uint8_t point, unsigned wanted) {
        uint8_t response[16];
        for (unsigned i = 0; i < 2; i++) s_getqCause[i] = s_getqSize[i] = 0;
        initializeTime();
        CDROM_REG0 = 0;
        CDROM_REG2 = 0x01;
        CDROM_REG2 = point;
        CDROM_REG1 = CDL_GETQ;
        waitCDRomIRQ();
        uint8_t cause = ackCDRomCause();
        readResponse(response);
        for (unsigned i = 0; i < wanted; i++) {
            uint32_t t = 15000000;
            if (!waitCDRomIRQWithTimeout(&t)) break;
            s_getqTime[i] = t;
            s_getqCause[i] = ackCDRomCause();
            s_getqSize[i] = readResponse(s_getqResponse[i]);
        }
        return cause == 3;
    }
)

CESTER_MAYBE_TEST(cdlGetQFound, test_instance,
    // Track 1 is a data track at 00:02:00, and the lead-out starts at 71:28:45. The drive takes
    // the first copy it comes across, so the lead-in time in bytes 3 to 5 varies.
    static const uint8_t points[] = {0x01, 0xa2};
    static const uint8_t expected[2][5] = {{0x41, 0x01, 0x00, 0x02, 0x00}, {0x01, 0xa2, 0x71, 0x28, 0x45}};
    for (unsigned i = 0; i < 2; i++) {
        int resetDone = resetCDRom();
        cester_assert_true(resetDone);
        if (!resetDone) return;
        int acked = getqRun(points[i], 1);
        uint8_t* q = s_getqResponse[0];
        ramsyscall_printf("GetQ 01 %02x: cause %i in %ius, %i bytes %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x\n",
                          points[i], s_getqCause[0], s_getqTime[0], s_getqSize[0], q[0], q[1], q[2], q[3], q[4], q[5], q[6],
                          q[7], q[8], q[9], q[10]);
        cester_assert_true(acked);
        cester_assert_uint_eq(2, s_getqCause[0]);
        cester_assert_uint_eq(11, s_getqSize[0]);
        // Of the lead-out only the ADR: burners give it the control bits of the first or of the last track.
        cester_assert_uint_eq(expected[i][0], i == 0 ? q[0] : q[0] & 0x0f);
        cester_assert_uint_eq(0x00, q[1]);
        cester_assert_uint_eq(expected[i][1], q[2]);
        cester_assert_uint_eq(0x00, q[6]);
        cester_assert_uint_eq(expected[i][2], q[7]);
        cester_assert_uint_eq(expected[i][3], q[8]);
        cester_assert_uint_eq(expected[i][4], q[9]);
        cester_assert_uint_lt(s_getqTime[0], 5000000);
    }
)

CESTER_MAYBE_TEST(cdlGetQNotFound, test_instance,
    // The disc has no track 99. After SeekL the search ends in two errors: 04h when the drive has
    // seen no sector header for about 8 s, and 40h when GetQ itself gives up at about 10 s.
    int resetDone = resetCDRom();
    int seekDone = resetDone && seekLTo(0, 2, 0x20);
    if (!seekDone) {
        cester_assert_true(seekDone);
        return;
    }
    int acked = getqRun(0x99, 2);
    for (unsigned i = 0; i < 2; i++) {
        ramsyscall_printf("GetQ 01 99: cause %i at %ius, %i bytes %02x %02x\n", s_getqCause[i], s_getqTime[i],
                          s_getqSize[i], s_getqResponse[i][0], s_getqResponse[i][1]);
    }
    resetCDRom();
    cester_assert_true(acked);
    cester_assert_uint_eq(5, s_getqCause[0]);
    cester_assert_uint_eq(2, s_getqSize[0]);
    cester_assert_uint_eq(0x06, s_getqResponse[0][0]);
    cester_assert_uint_eq(0x04, s_getqResponse[0][1]);
    cester_assert_uint_ge(s_getqTime[0], 7500000);
    cester_assert_uint_lt(s_getqTime[0], 9000000);
    cester_assert_uint_eq(5, s_getqCause[1]);
    cester_assert_uint_eq(2, s_getqSize[1]);
    cester_assert_uint_eq(0x04, s_getqResponse[1][0]);
    cester_assert_uint_eq(0x40, s_getqResponse[1][1]);
    cester_assert_uint_ge(s_getqTime[1], 9500000);
    cester_assert_uint_lt(s_getqTime[1], 11500000);
)
