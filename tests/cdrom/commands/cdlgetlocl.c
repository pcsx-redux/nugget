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

CESTER_TEST(cdlGetLocL, test_instances,
    int resetDone = resetCDRom();
    if (!resetDone) {
        cester_assert_true(resetDone);
        return;
    }

    initializeTime();
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_GETLOCL;
    uint32_t ackTime = waitCDRomIRQ();
    uint8_t cause1 = ackCDRomCause();
    uint8_t ctrl1 = CDROM_REG0 & ~3;
    uint8_t response[16];
    uint8_t responseSize = readResponse(response);
    uint8_t ctrl2 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause1b = CDROM_REG3_UC;

    cester_assert_uint_eq(3, cause1);
    cester_assert_uint_eq(0xe0, cause1b);
    cester_assert_uint_eq(0x38, ctrl1);
    cester_assert_uint_eq(0x18, ctrl2);
    // Nothing of value is actually being read right after initialization,
    // so there's no proper data in this response. There's somewhat of a
    // bug in the controller, where doing a GetLocL right after a reset
    // will actually work, whereas it shouldn't, as GetLocL is only supposed
    // to work during a data transfer.
    cester_assert_uint_eq(8, responseSize);
    // Typical value seems to be around 1ms, but has
    // been seen to spike high from time to time.
    cester_assert_uint_ge(ackTime, 500);
    cester_assert_uint_lt(ackTime, 7000);
    ramsyscall_printf("Basic getlocL, ack in %ius\n", ackTime);
)

CESTER_TEST(cdlGetLocLafterSeekP, test_instances,
    int resetDone = resetCDRom();
    if (!resetDone) {
        cester_assert_true(resetDone);
        return;
    }

    int seekDone = seekPTo(0x50, 0, 0);
    if (!seekDone) {
        cester_assert_true(seekDone);
        return;
    }

    initializeTime();
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_GETLOCL;
    uint32_t errorTime = waitCDRomIRQ();
    uint8_t cause1 = ackCDRomCause();
    uint8_t ctrl1 = CDROM_REG0 & ~3;
    uint8_t response[16];
    uint8_t responseSize = readResponse(response);
    uint8_t ctrl2 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause1b = CDROM_REG3_UC;

    cester_assert_uint_eq(5, cause1);
    cester_assert_uint_eq(0xe0, cause1b);
    cester_assert_uint_eq(0x38, ctrl1);
    cester_assert_uint_eq(0x18, ctrl2);
    // Since we've done a seekP, without a read, we will actually
    // error out here, unlike the previous test.
    cester_assert_uint_eq(2, responseSize);
    cester_assert_uint_eq(3, response[0]);
    cester_assert_uint_eq(0x80, response[1]);
    // Typical value seems to be around 750us, but has
    // been seen to spike high from time to time.
    cester_assert_uint_ge(errorTime, 500);
    cester_assert_uint_lt(errorTime, 7000);
    ramsyscall_printf("Basic getlocL after seekP, errored in %ius\n", errorTime);
)

CESTER_BODY(
    // Sends GetlocL. Returns how far the sector in the answer is from the given one, 1000 if the
    // answer is error 80h, and 2000 for anything else, no answer included.
    static int getLocLFrom(uint8_t m, uint8_t s, uint8_t f, const char* when) {
        initializeTime();
        CDROM_REG0 = 0;
        CDROM_REG1 = CDL_GETLOCL;
        uint32_t time = waitCDRomIRQ();
        uint8_t cause = ackCDRomCause();
        uint8_t response[16];
        uint8_t size = readResponse(response);
        ramsyscall_printf("GetlocL %s: cause %i, %i bytes, %02x:%02x:%02x mode %02x, in %ius\n", when, cause, size,
                          response[0], response[1], response[2], response[3], time);
        if ((cause == 5) && (size == 2) && (response[1] == 0x80)) return 1000;
        if ((cause != 3) || (size != 8) || (response[3] != 2)) return 2000;
        return (int)MSF2LBA(btoi(response[0]), btoi(response[1]), btoi(response[2])) -
               (int)MSF2LBA(btoi(m), btoi(s), btoi(f));
    }

    // Starts a read at double speed, and waits for a number of sectors.
    static int startRead(uint8_t m, uint8_t s, uint8_t f, unsigned sectors) {
        if (!setMode(0x80) || !setLoc(m, s, f)) return 0;
        initializeTime();
        CDROM_REG0 = 0;
        CDROM_REG1 = CDL_READN;
        waitCDRomIRQ();
        if (ackCDRomCause() != 3) return 0;
        discardResponse();
        while (sectors--) {
            waitCDRomIRQ();
            uint8_t cause = ackCDRomCause();
            discardResponse();
            if (cause != 1) return 0;
        }
        return 1;
    }
)

// The drive goes round and round over the same few sectors after a SeekL or a Pause, and still reads
// their headers. Star Ixiom and Ballerburg send GetlocL after a Pause until they get one.
CESTER_TEST(cdlGetLocLafterSeekL, test_instances,
    cester_assert_true(resetCDRom());
    cester_assert_true(seekLTo(0x22, 0x15, 0x25));
    int distance = getLocLFrom(0x22, 0x15, 0x25, "after a SeekL");
    cester_assert_int_ge(distance, -9);
    cester_assert_int_le(distance, 9);
)

CESTER_TEST(cdlGetLocLafterPause, test_instances,
    cester_assert_true(resetCDRom());
    cester_assert_true(startRead(0x22, 0x15, 0x25, 3));
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_PAUSE;
    uint8_t cause = 0;
    // A sector can still come before the answer.
    for (unsigned i = 0; (i < 4) && (cause != 2); i++) {
        waitCDRomIRQ();
        cause = ackCDRomCause();
        discardResponse();
    }
    int distance = getLocLFrom(0x22, 0x15, 0x27, "after a Pause");
    cester_assert_uint_eq(2, cause);
    cester_assert_int_ge(distance, -9);
    cester_assert_int_le(distance, 9);
)

// But not on the way to the first sector of a read.
CESTER_TEST(cdlGetLocLWhileReadSeeks, test_instances,
    cester_assert_true(resetCDRom());
    cester_assert_true(startRead(0x22, 0x15, 0x25, 3));
    int started = startRead(0x00, 0x02, 0x16, 0);
    int distance = getLocLFrom(0x00, 0x02, 0x16, "during the seek of a ReadN");
    resetCDRom();
    cester_assert_true(started);
    cester_assert_int_eq(1000, distance);
)
