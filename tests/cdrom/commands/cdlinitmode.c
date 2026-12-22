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

// Init sets the mode to 20h, single speed and whole sectors, whatever it was, and keeps the filter.
CESTER_BODY(
    // Returns the cause, or 0 when nothing came.
    static uint8_t shortCommand(uint8_t command, uint8_t response[16], uint8_t *size) {
        CDROM_REG0 = 0;
        CDROM_REG1 = command;
        uint32_t timeout = 6000000;
        int ok = waitCDRomIRQWithTimeout(&timeout);
        uint8_t cause = ok ? ackCDRomCause() : 0;
        __builtin_memset(response, 0xee, 16);
        *size = ok ? readResponse(response) : 0;
        return cause;
    }

    static int setFilter(uint8_t file, uint8_t channel) {
        uint8_t response[16];
        uint8_t size;
        CDROM_REG0 = 0;
        CDROM_REG2 = file;
        CDROM_REG2 = channel;
        return shortCommand(CDL_SETFILTER, response, &size) == 3;
    }

    struct InitParams {
        uint8_t before[5];
        uint8_t after[5];
        uint8_t causes[4];
    };

    // Setmode and Setfilter, then GetParam before and after an Init.
    static struct InitParams paramsAroundInit(uint8_t mode, uint8_t file, uint8_t channel) {
        struct InitParams p;
        uint8_t response[16];
        uint8_t size;
        setMode(mode);
        setFilter(file, channel);
        p.causes[0] = shortCommand(CDL_GETMODE, response, &size);
        __builtin_memcpy(p.before, response, 5);
        p.causes[1] = shortCommand(CDL_INIT, response, &size);
        uint32_t timeout = 30000000;
        p.causes[2] = waitCDRomIRQWithTimeout(&timeout) ? ackCDRomCause() : 0;
        readResponse(response);
        p.causes[3] = shortCommand(CDL_GETMODE, response, &size);
        __builtin_memcpy(p.after, response, 5);
        ramsyscall_printf("Init: mode %02x filter %02x %02x, GetParam before %02x %02x %02x %02x %02x, after %02x %02x %02x %02x %02x, causes %i %i %i %i\n",
                          mode, file, channel, p.before[0], p.before[1], p.before[2], p.before[3], p.before[4],
                          p.after[0], p.after[1], p.after[2], p.after[3], p.after[4], p.causes[0], p.causes[1],
                          p.causes[2], p.causes[3]);
        return p;
    }
)

CESTER_MAYBE_TEST(cdlInitSetsMode, test_instance,
    int resetDone = resetCDRom();
    if (!resetDone) {
        cester_assert_true(resetDone);
        return;
    }
    static const uint8_t modes[] = {0x00, 0x01, 0x86, 0xc8, 0xcf};
    for (unsigned i = 0; i < sizeof(modes); i++) {
        struct InitParams p = paramsAroundInit(modes[i], 0x05, 0x03);
        cester_assert_uint_eq(3, p.causes[0]);
        cester_assert_uint_eq(modes[i], p.before[1]);
        cester_assert_uint_eq(5, p.before[3]);
        cester_assert_uint_eq(3, p.before[4]);
        cester_assert_uint_eq(3, p.causes[1]);
        cester_assert_uint_eq(2, p.causes[2]);
        cester_assert_uint_eq(3, p.causes[3]);
        cester_assert_uint_eq(0x20, p.after[1]);
        cester_assert_uint_eq(0, p.after[2]);
        // The filter stays.
        cester_assert_uint_eq(5, p.after[3]);
        cester_assert_uint_eq(3, p.after[4]);
    }
    setFilter(0, 0);
    setMode(0);
)

// And what a read gives right after it, with no Setmode in between: whole sectors from the header on.
CESTER_MAYBE_TEST(cdlInitSectorSize, test_instance,
    int resetDone = resetCDRom();
    if (!resetDone) {
        cester_assert_true(resetDone);
        return;
    }
    setMode(0x80);
    uint8_t response[16];
    uint8_t size;
    uint8_t cause1 = shortCommand(CDL_INIT, response, &size);
    uint32_t timeout = 30000000;
    uint8_t cause2 = waitCDRomIRQWithTimeout(&timeout) ? ackCDRomCause() : 0;
    readResponse(response);
    int located = setLoc(0, 2, 0x16);
    uint8_t cause3 = shortCommand(CDL_READN, response, &size);
    timeout = 30000000;
    uint8_t cause4 = waitCDRomIRQWithTimeout(&timeout) ? ackCDRomCause() : 0;
    readResponse(response);
    uint8_t head[4] = {0};
    uint32_t bytes = 0;
    if (cause4 == 1) {
        CDROM_REG0 = 0;
        CDROM_REG3 = 0x80;
        initializeTime();
        while (((CDROM_REG0 & 0x40) == 0) && (updateTime() < 10000));
        while (((CDROM_REG0 & 0x40) != 0) && (bytes < 4000)) {
            uint8_t b = CDROM_REG2;
            if (bytes < 4) head[bytes] = b;
            bytes++;
        }
        CDROM_REG3 = 0;
    }
    shortCommand(CDL_PAUSE, response, &size);
    timeout = 3000000;
    if (waitCDRomIRQWithTimeout(&timeout)) ackCDRomCause();
    readResponse(response);
    ramsyscall_printf("Init then ReadN: causes %i %i %i %i, %i bytes, first %02x %02x %02x %02x\n", cause1, cause2,
                      cause3, cause4, bytes, head[0], head[1], head[2], head[3]);
    cester_assert_true(located);
    cester_assert_uint_eq(3, cause1);
    cester_assert_uint_eq(2, cause2);
    cester_assert_uint_eq(3, cause3);
    cester_assert_uint_eq(1, cause4);
    cester_assert_uint_eq(2340, bytes);
    cester_assert_uint_eq(0x00, head[0]);
    cester_assert_uint_eq(0x02, head[1]);
    cester_assert_uint_eq(0x16, head[2]);
    cester_assert_uint_eq(0x02, head[3]);
    setMode(0);
)
