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

// The controller remembers one command that owes a second response. Every new
// command replaces it, so the older command loses its second response, while
// what it started goes on. GetID sends its second response straight away and
// keeps it.

CESTER_BODY(
    // Sends `command`, then a Nop after its acknowledge if `nop` is set. Returns the first
    // cause that is not one of the acknowledges, 0 if none came for `timeout` us, and 0xff for an
    // interrupt without a cause or for sectors that never stop.
    static uint8_t cancelRun(uint8_t command, int hasParam, uint8_t param, int nop, uint32_t timeout, unsigned* acks) {
        uint8_t response[16];
        unsigned sectors = 0;
        *acks = 0;
        initializeTime();
        CDROM_REG0 = 0;
        if (hasParam) CDROM_REG2 = param;
        CDROM_REG1 = command;
        while (1) {
            uint32_t t = timeout;
            if (!waitCDRomIRQWithTimeout(&t)) return 0;
            uint8_t cause = ackCDRomCause();
            readResponse(response);
            // A sector that was already on its way does not count.
            if ((cause == 1) && (command == CDL_PAUSE) && (++sectors < 10)) continue;
            if ((cause == 0) || (sectors >= 10)) return 0xff;
            if (cause != 3) return cause;
            (*acks)++;
            if (nop && (*acks == 1)) {
                CDROM_REG0 = 0;
                CDROM_REG1 = CDL_NOP;
            }
        }
    }

    // Brings the drive into the state the command needs to take a while.
    static int cancelPrepare(uint8_t command) {
        if (!resetCDRom()) return 0;
        unsigned acks;
        if ((command == CDL_INIT) || (command == CDL_STANDBY)) return cancelRun(CDL_STOP, 0, 0, 0, 3000000, &acks) == 2;
        if ((command == CDL_SEEKL) || (command == CDL_SEEKP)) return seekPTo(0, 2, 0) && setLoc(0x60, 0, 0);
        if (command == CDL_PAUSE) return setLoc(0, 2, 0x10) && (cancelRun(CDL_READN, 0, 0, 0, 3000000, &acks) == 1);
        return 1;
    }

    static uint32_t cancelPosition() {
        uint8_t response[16];
        CDROM_REG0 = 0;
        CDROM_REG1 = CDL_GETLOCP;
        waitCDRomIRQ();
        uint8_t cause = ackCDRomCause();
        if ((readResponse(response) != 8) || (cause != 3)) return 0;
        return MSF2LBA(btoi(response[5]), btoi(response[6]), btoi(response[7]));
    }
)

CESTER_MAYBE_TEST(newCommandCancelsSecondResponse, test_instance,
    static const uint8_t commands[] = {CDL_INIT, CDL_STANDBY, CDL_STOP, CDL_SEEKL, CDL_SEEKP, CDL_READT, CDL_READTOC};
    for (unsigned i = 0; i < sizeof(commands); i++) {
        uint8_t command = commands[i];
        int isSession = command == CDL_READT;
        int isSeek = (command == CDL_SEEKL) || (command == CDL_SEEKP);
        unsigned aloneAcks, nopAcks;
        int ready = cancelPrepare(command);
        uint8_t alone = cancelRun(command, isSession, 1, 0, 10000000, &aloneAcks);
        uint32_t aloneTime = updateTime();
        ready = ready && cancelPrepare(command);
        // Three times as long as the command took on its own, and at least 3 s.
        uint32_t wait = aloneTime * 3 < 3000000 ? 3000000 : aloneTime * 3;
        uint8_t withNop = cancelRun(command, isSession, 1, 1, wait, &nopAcks);
        uint32_t position = isSeek ? cancelPosition() : 0;
        ramsyscall_printf("Command %02x: alone %i in %ius, with a Nop %i after %i acknowledges, LBA %i\n", command, alone,
                          aloneTime, withNop, nopAcks, position);
        cester_assert_true(ready);
        cester_assert_uint_eq(1, aloneAcks);
        cester_assert_uint_eq(2, alone);
        cester_assert_uint_eq(2, nopAcks);
        cester_assert_uint_eq(0, withNop);
        // The seek itself went on: the head waits within a second before the target.
        if (isSeek) {
            cester_assert_uint_ge(position, MSF2LBA(59, 59, 0));
            cester_assert_uint_le(position, MSF2LBA(60, 0, 5));
        }
    }
)

CESTER_MAYBE_TEST(newCommandKeepsPauseAndGetIDApart, test_instance,
    // Pause while reading loses its second response the same way. GetID does not.
    unsigned acks;
    int ready = cancelPrepare(CDL_PAUSE);
    uint8_t pauseAlone = cancelRun(CDL_PAUSE, 0, 0, 0, 2000000, &acks);
    ready = ready && cancelPrepare(CDL_PAUSE);
    uint8_t pauseNop = cancelRun(CDL_PAUSE, 0, 0, 1, 2000000, &acks);
    unsigned pauseAcks = acks;
    ready = ready && cancelPrepare(CDL_GETID);
    uint8_t idNop = cancelRun(CDL_GETID, 0, 0, 1, 2000000, &acks);
    ramsyscall_printf("Pause alone %i, with a Nop %i after %i acknowledges; GetID with a Nop %i\n", pauseAlone, pauseNop,
                      pauseAcks, idNop);
    // The Nop of the last run still answers.
    uint32_t t = 100000;
    int nopAnswered = waitCDRomIRQWithTimeout(&t);
    uint8_t nopCause = ackCDRomCause();
    discardResponse();
    cester_assert_true(ready);
    cester_assert_uint_eq(2, pauseAlone);
    cester_assert_uint_eq(0, pauseNop);
    cester_assert_uint_eq(2, pauseAcks);
    cester_assert_uint_eq(2, idNop);
    cester_assert_true(nopAnswered);
    cester_assert_uint_eq(3, nopCause);
)
