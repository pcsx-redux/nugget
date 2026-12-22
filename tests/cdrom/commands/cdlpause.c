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
    // Sends Pause and returns the cause of its first response. An accepted one still owes a second
    // response, which has to be out of the way before the next command.
    static uint8_t pauseSend(uint8_t response[16], uint8_t* size, uint8_t* second) {
        *second = 0;
        response[0] = response[1] = 0xff;
        CDROM_REG0 = 0;
        CDROM_REG1 = CDL_PAUSE;
        waitCDRomIRQ();
        uint8_t cause = ackCDRomCause();
        *size = readResponse(response);
        if (cause == 3) {
            uint32_t t = 2000000;
            if (waitCDRomIRQWithTimeout(&t)) *second = ackCDRomCause();
            discardResponse();
        }
        return cause;
    }

    // Starts `command` towards 60:00:00 from the start of the disc and sends Nop and Pause in turn.
    // Counts the pauses refused before the seek ends. `after` and `second` are the two responses to
    // a Pause sent once the seek has ended. Returns 0 on a failed step.
    static int pauseDuringSeek(uint8_t command, unsigned* refused, unsigned* wrong, uint8_t* after, uint8_t* second) {
        *refused = *wrong = 0;
        *after = *second = 0;
        if (!resetCDRom()) return 0;
        if (!seekPTo(0, 2, 0)) return 0;
        if (!setLoc(0x60, 0, 0)) return 0;
        uint8_t response[16];
        uint8_t size;
        initializeTime();
        CDROM_REG0 = 0;
        CDROM_REG1 = command;
        waitCDRomIRQ();
        if (ackCDRomCause() != 3) return 0;
        discardResponse();
        int seeking = 0;
        while (updateTime() < 10000000) {
            uint8_t stat = getCtrl();
            discardResponse();
            if (stat & 0x40) seeking = 1;
            uint8_t cause = pauseSend(response, &size, second);
            if (seeking && !(stat & 0x40)) {
                *after = cause;
                return 1;
            }
            // The seek can end between the Nop and the Pause.
            if (cause == 3) {
                *after = cause;
                return seeking && !(response[0] & 0x40);
            }
            if ((cause == 5) && (size == 2) && (response[1] == 0x80)) (*refused)++;
            else (*wrong)++;
            uint32_t t = updateTime();
            while ((updateTime() - t) < 20000);
        }
        return 0;
    }
)

CESTER_MAYBE_TEST(cdlPauseDuringSeek, test_instance,
    // Pause fails with error 80h for the whole seek: explicit ones, and the one that Play starts with.
    // Once the seek has ended, Pause works.
    static const uint8_t commands[] = {CDL_SEEKL, CDL_SEEKP, CDL_PLAY};
    for (unsigned i = 0; i < 3; i++) {
        unsigned refused, wrong;
        uint8_t after, second;
        int ok = pauseDuringSeek(commands[i], &refused, &wrong, &after, &second);
        ramsyscall_printf("Pause during command %02x: refused %i, other %i, then causes %i and %i at %ius\n", commands[i],
                          refused, wrong, after, second, updateTime());
        cester_assert_true(ok);
        cester_assert_uint_ge(refused, 10);
        cester_assert_uint_eq(0, wrong);
        cester_assert_uint_eq(3, after);
        cester_assert_uint_eq(2, second);
        // Leave no play behind.
        resetCDRom();
    }
)
