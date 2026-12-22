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
    // Starts `command` towards 60:00:00 from the start of the disc and sends Pause and Nop in turn.
    // Counts the pauses refused before the seek ends. Returns 0 on a failed step.
    static int pauseDuringSeek(uint8_t command, unsigned* refused, unsigned* wrong, uint8_t* lastCause, uint8_t* lastStat) {
        *refused = *wrong = 0;
        *lastCause = *lastStat = 0xff;
        if (!resetCDRom()) return 0;
        if (!seekPTo(0, 2, 0)) return 0;
        if (!setLoc(0x60, 0, 0)) return 0;
        uint8_t response[16];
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
            if (seeking && !(stat & 0x40)) return 1;
            CDROM_REG0 = 0;
            CDROM_REG1 = CDL_PAUSE;
            waitCDRomIRQ();
            *lastCause = ackCDRomCause();
            uint8_t size = readResponse(response);
            *lastStat = response[0];
            // The seek can end between the Nop and the Pause, so an accepted Pause ends the run.
            if (*lastCause == 3) return seeking && !(response[0] & 0x40);
            if ((*lastCause == 5) && (size == 2) && (response[1] == 0x80)) (*refused)++;
            else (*wrong)++;
            uint32_t t = updateTime();
            while ((updateTime() - t) < 20000);
        }
        return 0;
    }
)

CESTER_MAYBE_TEST(cdlPauseDuringSeek, test_instance,
    // Pause fails with error 80h for the whole seek: explicit ones, and those that Play starts with.
    static const uint8_t commands[] = {CDL_SEEKL, CDL_SEEKP, CDL_PLAY};
    for (unsigned i = 0; i < 3; i++) {
        unsigned refused, wrong;
        uint8_t cause, stat;
        int ok = pauseDuringSeek(commands[i], &refused, &wrong, &cause, &stat);
        ramsyscall_printf("Pause during command %02x: refused %i, other %i, last cause %i stat %02x at %ius\n", commands[i],
                          refused, wrong, cause, stat, updateTime());
        cester_assert_true(ok);
        cester_assert_uint_ge(refused, 10);
        cester_assert_uint_eq(0, wrong);
        // Leave no play behind.
        resetCDRom();
    }
)
