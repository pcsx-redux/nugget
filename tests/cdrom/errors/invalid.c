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

CESTER_TEST(invalid0, test_instance,
    int resetDone = resetCDRom();
    if (!resetDone) {
        cester_assert_true(resetDone);
        return;
    }

    initializeTime();

    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_SYNC;

    uint32_t errorTime = waitCDRomIRQ();
    uint8_t cause1 = ackCDRomCause();
    uint8_t ctrl1 = CDROM_REG0 & ~3;
    uint8_t response1[16];
    uint8_t responseSize1 = readResponse(response1);
    uint8_t ctrl2 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause1b = CDROM_REG3_UC;

    cester_assert_uint_eq(5, cause1);
    cester_assert_uint_eq(0xe0, cause1b);
    cester_assert_uint_eq(3, response1[0]);
    cester_assert_uint_eq(0x40, response1[1]);
    cester_assert_uint_eq(2, responseSize1);
    cester_assert_uint_eq(0x38, ctrl1);
    cester_assert_uint_eq(0x18, ctrl2);
    // Typical value seems to be around 750us.
    cester_assert_uint_ge(errorTime, 500);
    cester_assert_uint_lt(errorTime, 7000);
    ramsyscall_printf("Invalid command 0: errored in %ius\n", errorTime);
)

CESTER_TEST(invalidUnused, test_instance,
    // Unused opcodes in the middle of the table error out the same way 00h does.
    static const uint8_t opcodes[] = {0x17, 0x18, 0x20, 0x4f};
    for (unsigned i = 0; i < sizeof(opcodes); i++) {
        int resetDone = resetCDRom();
        if (!resetDone) {
            cester_assert_true(resetDone);
            return;
        }

        initializeTime();

        CDROM_REG0 = 0;
        CDROM_REG1 = opcodes[i];

        uint32_t errorTime = waitCDRomIRQ();
        uint8_t cause = ackCDRomCause();
        uint8_t response[16] = {0};
        uint8_t responseSize = readResponse(response);

        ramsyscall_printf("Invalid command %02x: cause %i, %i bytes %02x %02x, errored in %ius\n", opcodes[i], cause,
                          responseSize, response[0], response[1], errorTime);
        cester_assert_uint_eq(5, cause);
        cester_assert_uint_eq(2, responseSize);
        cester_assert_uint_eq(3, response[0]);
        cester_assert_uint_eq(0x40, response[1]);
        cester_assert_uint_ge(errorTime, 500);
        cester_assert_uint_lt(errorTime, 7000);
    }
)

// Skipped under PCSX_TESTS until the Redux fix (a parameter write between a command and the
// next re-ran the previous command) lands; confirmed on SCPH-1000/5501/7001.
CESTER_MAYBE_TEST(parameterWithoutCommand, test_instance,
    // A parameter byte starts nothing until its command is written, however soon after the
    // previous command it lands and however long the command takes to come.
    int resetDone = resetCDRom();
    if (!resetDone) {
        cester_assert_true(resetDone);
        return;
    }

    initializeTime();
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_NOP;
    waitCDRomIRQ();
    uint8_t causeNop = ackCDRomCause();
    discardResponse();

    CDROM_REG0 = 0;
    CDROM_REG2 = 0;
    uint32_t time = 50000;
    int early = waitCDRomIRQWithTimeout(&time);
    uint8_t causeEarly = ackCDRomCause();
    uint8_t responseEarly[16] = {0};
    uint8_t responseEarlySize = readResponse(responseEarly);

    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_SETMODE;
    time = 50000;
    int answered = waitCDRomIRQWithTimeout(&time);
    uint8_t cause = ackCDRomCause();
    uint8_t response[16] = {0};
    uint8_t responseSize = readResponse(response);

    ramsyscall_printf("Parameter alone: irq %i, cause %i, %i bytes %02x %02x; then SetMode: irq %i, cause %i, %i bytes %02x %02x\n",
                      early, causeEarly, responseEarlySize, responseEarly[0], responseEarly[1], answered, cause,
                      responseSize, response[0], response[1]);
    cester_assert_uint_eq(3, causeNop);
    cester_assert_false(early);
    cester_assert_uint_eq(0, causeEarly);
    cester_assert_uint_eq(0, responseEarlySize);
    cester_assert_true(answered);
    cester_assert_uint_eq(3, cause);
    cester_assert_uint_eq(1, responseSize);
)
