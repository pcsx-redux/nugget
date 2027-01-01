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

// A read command sent while a SeekP or a SeekL is still running. Logs every interrupt
// that follows, with the sector header for each data-ready one.

// clang-format off

CESTER_BODY(
    typedef struct {
        uint32_t time;
        uint8_t cause;
        uint8_t status;
        uint8_t header[4];
    } SeekReadEvent;

    // With `resend`, Setloc and Setmode go between the seek and the read, as in Destruction Derby Raw.
    static unsigned readDuringSeek(uint8_t seekCommand, uint8_t readCommand, int resend, uint8_t fromS, uint8_t fromF,
                                   uint8_t toS, uint8_t toF, SeekReadEvent events[8], uint32_t* ackTime) {
        if (!resetCDRom()) return 0;
        if (!setMode(0x20)) return 0;
        if (!seekPTo(0, fromS, fromF)) return 0;
        if (!setLoc(0, toS, toF)) return 0;

        initializeTime();
        while (updateTime() < 50000);
        initializeTime();

        CDROM_REG0 = 0;
        CDROM_REG1 = seekCommand;
        *ackTime = waitCDRomIRQ();
        ackCDRomCause();
        discardResponse();
        if (resend) {
            if (!setLoc(0, toS, toF)) return 0;
            if (!setMode(0x20)) return 0;
        }

        initializeTime();
        CDROM_REG0 = 0;
        CDROM_REG1 = readCommand;

        unsigned count = 0;
        unsigned dataReady = 0;
        while (count < 8) {
            uint32_t timeout = 3000000;
            if (!waitCDRomIRQWithTimeout(&timeout)) break;
            SeekReadEvent* e = &events[count++];
            e->time = timeout;
            e->cause = ackCDRomCause();
            uint8_t response[16];
            readResponse(response);
            e->status = response[0];
            e->header[0] = e->header[1] = e->header[2] = e->header[3] = 0;
            if (e->cause == 1) {
                CDROM_REG0 = 0;
                CDROM_REG3 = 0x80;
                while ((CDROM_REG0 & 0x40) == 0);
                for (unsigned i = 0; i < 4; i++) e->header[i] = CDROM_REG2;
                CDROM_REG3 = 0;
                if (++dataReady == 2) {
                    CDROM_REG0 = 0;
                    CDROM_REG1 = CDL_PAUSE;
                }
            }
        }
        return count;
    }

    static void printSeekReadEvents(const char* name, uint32_t ackTime, const SeekReadEvent* events,
                                    unsigned count) {
        ramsyscall_printf("%s, seek ack in %ius, %u events:", name, ackTime, count);
        for (unsigned i = 0; i < count; i++) {
            const SeekReadEvent* e = &events[i];
            ramsyscall_printf(" [%ius int%u stat %02x", e->time, e->cause, e->status);
            if (e->cause == 1) {
                ramsyscall_printf(" hdr %02x:%02x:%02x m%u", e->header[0], e->header[1], e->header[2], e->header[3]);
            }
            ramsyscall_printf("]");
        }
        ramsyscall_printf("\n");
    }

    static int firstDataHeaderIs(const SeekReadEvent* events, unsigned count, uint8_t s, uint8_t f) {
        for (unsigned i = 0; i < count; i++) {
            // The seek must not complete before the read delivers data.
            if (events[i].cause == 2) return 0;
            if (events[i].cause != 1) continue;
            return (events[i].header[0] == 0) && (events[i].header[1] == s) && (events[i].header[2] == f);
        }
        return 0;
    }
)

CESTER_TEST(readNDuringSeekPFar, test_instances,
    SeekReadEvent events[8];
    uint32_t ackTime = 0;
    unsigned count = readDuringSeek(CDL_SEEKP, CDL_READN, 0, 0x02, 0x00, 0x04, 0x00, events, &ackTime);
    printSeekReadEvents("ReadN during seekP 00:02:00 to 00:04:00", ackTime, events, count);
    cester_assert_true(firstDataHeaderIs(events, count, 0x04, 0x00));
)

CESTER_TEST(readSDuringSeekPSamePlace, test_instances,
    SeekReadEvent events[8];
    uint32_t ackTime = 0;
    unsigned count = readDuringSeek(CDL_SEEKP, CDL_READS, 0, 0x02, 0x16, 0x02, 0x16, events, &ackTime);
    printSeekReadEvents("ReadS during seekP 00:02:16 to 00:02:16", ackTime, events, count);
    cester_assert_true(firstDataHeaderIs(events, count, 0x02, 0x16));
)

CESTER_TEST(readNDuringSeekLFar, test_instances,
    SeekReadEvent events[8];
    uint32_t ackTime = 0;
    unsigned count = readDuringSeek(CDL_SEEKL, CDL_READN, 0, 0x02, 0x00, 0x04, 0x00, events, &ackTime);
    printSeekReadEvents("ReadN during seekL 00:02:00 to 00:04:00", ackTime, events, count);
    cester_assert_true(firstDataHeaderIs(events, count, 0x04, 0x00));
)

CESTER_TEST(readSDuringSeekLSamePlace, test_instances,
    SeekReadEvent events[8];
    uint32_t ackTime = 0;
    unsigned count = readDuringSeek(CDL_SEEKL, CDL_READS, 0, 0x02, 0x16, 0x02, 0x16, events, &ackTime);
    printSeekReadEvents("ReadS during seekL 00:02:16 to 00:02:16", ackTime, events, count);
    cester_assert_true(firstDataHeaderIs(events, count, 0x02, 0x16));
)

CESTER_TEST(readNDuringSeekLAfterSetlocAndSetmode, test_instances,
    SeekReadEvent events[8];
    uint32_t ackTime = 0;
    unsigned count = readDuringSeek(CDL_SEEKL, CDL_READN, 1, 0x02, 0x00, 0x08, 0x68, events, &ackTime);
    printSeekReadEvents("ReadN after Setloc and Setmode during seekL 00:02:00 to 00:08:68", ackTime, events, count);
    cester_assert_true(firstDataHeaderIs(events, count, 0x08, 0x68));
)

CESTER_BODY(
    // Sends Setloc and a seek right after the 6th sector of a read, as Sentient does to go to the next
    // file, and counts the sectors that come before the seek completes. Returns -1 if something else came.
    static int sectorsAfterSeek(const char* name, uint8_t seekCommand) {
        if (!resetCDRom() || !setMode(0x20) || !setLoc(0, 0x02, 0x16)) return -1;
        initializeTime();
        CDROM_REG0 = 0;
        CDROM_REG1 = CDL_READN;
        waitCDRomIRQ();
        if (ackCDRomCause() != 3) return -1;
        discardResponse();
        for (unsigned i = 0; i < 6; i++) {
            waitCDRomIRQ();
            uint8_t cause = ackCDRomCause();
            discardResponse();
            if (cause != 1) return -1;
        }
        if (!setLoc(0, 0x04, 0x00)) return -1;
        initializeTime();
        CDROM_REG0 = 0;
        CDROM_REG1 = seekCommand;
        int sectors = 0;
        ramsyscall_printf("%s after six sectors:", name);
        while (1) {
            uint32_t timeout = 3000000;
            if (!waitCDRomIRQWithTimeout(&timeout)) break;
            uint8_t cause = ackCDRomCause();
            discardResponse();
            ramsyscall_printf(" int%u at %ius", cause, timeout);
            if (cause == 1) sectors++;
            if ((cause == 2) || (cause == 5)) {
                ramsyscall_printf("\n");
                return cause == 2 ? sectors : -1;
            }
        }
        ramsyscall_printf(" and no more\n");
        return -1;
    }
)

CESTER_TEST(seekLStopsTheRead, test_instances,
    cester_assert_int_eq(0, sectorsAfterSeek("SeekL", CDL_SEEKL));
)

CESTER_TEST(seekPStopsTheRead, test_instances,
    cester_assert_int_eq(0, sectorsAfterSeek("SeekP", CDL_SEEKP));
)

// A game that reads on somewhere else without a Pause. The acknowledge of the ReadN has the read bit, and a
// GetStat right after it has that one or already the seek bit. Sony's libds sends the next command only once it has
// seen the read bit: in Worms Pinball (Europe) that next command is another Setloc and ReadN.
CESTER_TEST(readNDuringReadHasReadBit, test_instances,
    cester_assert_true(resetCDRom() && setMode(0xa0) && setLoc(0, 0x02, 0x16));
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_READN;
    waitCDRomIRQ();
    cester_assert_uint_eq(3, ackCDRomCause());
    discardResponse();
    for (unsigned i = 0; i < 6; i++) {
        waitCDRomIRQ();
        cester_assert_uint_eq(1, ackCDRomCause());
        discardResponse();
    }
    cester_assert_true(setLoc(0, 0x04, 0x00));
    uint8_t stats[2] = {0, 0};
    uint8_t causes[2] = {0, 0};
    for (unsigned i = 0; i < 2; i++) {
        uint8_t response[16];
        CDROM_REG0 = 0;
        CDROM_REG1 = i == 0 ? CDL_READN : CDL_NOP;
        waitCDRomIRQ();
        causes[i] = ackCDRomCause();
        readResponse(response);
        stats[i] = response[0];
    }
    initializeTime();
    uint32_t timeout = 3000000;
    int got = waitCDRomIRQWithTimeout(&timeout);
    uint8_t cause = ackCDRomCause();
    discardResponse();
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_PAUSE;
    for (unsigned i = 0; i < 8; i++) {
        uint32_t left = 2000000;
        if (!waitCDRomIRQWithTimeout(&left)) break;
        uint8_t end = ackCDRomCause();
        discardResponse();
        if (end == 2) break;
    }
    ramsyscall_printf("ReadN in the middle of a read: stat %02x, then %02x, int%u after %ius\n", stats[0], stats[1],
                      cause, timeout);
    cester_assert_uint_eq(3, causes[0]);
    cester_assert_uint_eq(3, causes[1]);
    cester_assert_uint_eq(0x22, stats[0]);
    cester_assert_true((stats[1] == 0x22) || (stats[1] == 0x42));
    cester_assert_true(got);
    cester_assert_uint_eq(1, cause);
)
