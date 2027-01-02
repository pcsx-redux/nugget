// SeekL and SeekP to a sector close to the head only wait for the disc to bring it round: SeekL completes two sectors
// before its target, SeekP three to five. A turn of the disc is 9.5 sectors there, 63ms at double speed.

// clang-format off

CESTER_BODY(
    // Reads frames 40 to 42, then seeks. The time from the seek command to its completion, or 0.
    static uint32_t closeSeek(uint8_t command, uint8_t frame) {
        uint8_t response[16];
        if (!setLoc(0, 0x05, 0x40)) return 0;
        CDROM_REG0 = 0;
        CDROM_REG1 = CDL_READN;
        waitCDRomIRQ();
        if (ackCDRomCause() != 3) return 0;
        readResponse(response);
        for (unsigned i = 0; i < 3; i++) {
            waitCDRomIRQ();
            if (ackCDRomCause() != 1) return 0;
            readResponse(response);
        }
        if (!setLoc(0, 0x05, frame)) return 0;
        initializeTime();
        CDROM_REG0 = 0;
        CDROM_REG1 = command;
        uint8_t cause;
        do {
            waitCDRomIRQ();
            cause = ackCDRomCause();
            readResponse(response);
        } while ((cause == 1) || (cause == 3));
        return cause == 2 ? updateTime() : 0;
    }
    // How many of 4 seeks to each of these frames, from 41h on, take as long as the disc needs.
    static unsigned closeSeeks(uint8_t command, unsigned frames, uint32_t sectorTime, unsigned sectorsBefore) {
        unsigned good = 0;
        for (unsigned i = 0; i < (frames * 4); i++) {
            const int ahead = (int)(i / 4) - 1;
            const uint32_t time = closeSeek(command, 0x42 + ahead);
            const uint32_t expected = sectorTime * (19 + 2 * (ahead - (int)sectorsBefore)) / 2;
            ramsyscall_printf("%s %i sectors ahead: %ius, disc %ius\n", command == CDL_SEEKP ? "SeekP" : "SeekL", ahead, time, expected);
            if ((time > (expected - 12000)) && (time < (expected + 16000))) good++;
        }
        return good;
    }
)

CESTER_MAYBE_TEST(seekPCloseToTheHead, test_instances,
    cester_assert_true(resetCDRom());
    cester_assert_true(setMode(0xa0));
    cester_assert_uint_ge(closeSeeks(CDL_SEEKP, 3, 6667, 4), 11);
    cester_assert_true(setMode(0x20));
    cester_assert_uint_ge(closeSeeks(CDL_SEEKP, 3, 13333, 4), 11);
)

// The sector right after the head's sometimes comes early enough for a SeekL to catch it at once, so it's left out.
CESTER_MAYBE_TEST(seekLCloseToTheHead, test_instances,
    cester_assert_true(resetCDRom());
    cester_assert_true(setMode(0xa0));
    cester_assert_uint_ge(closeSeeks(CDL_SEEKL, 2, 6667, 2), 7);
)
