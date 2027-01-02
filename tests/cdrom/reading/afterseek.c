// A read of the sector that a SeekL has just gone to. SeekL completes one or two sectors before its target and the head
// stays on that track. So a read sent at once gets the sector 6 or 12ms later at double speed, or a turn of the disc
// after that, which takes about 65ms here. The read bit of GetStat shows up 2 to 5ms before the sector.
// Who Wants to Be a Millionaire - 2nd Edition (Europe) reads the second sector of its file index this way.

// clang-format off

CESTER_BODY(
    // Times from the read command to the first GetStat with the read bit, and to the first sector.
    static int readAfterSeek(uint8_t readCommand, uint32_t* bitAt, uint32_t* sectorAt) {
        if (!setLoc(0, 0x05, 0x46)) return 0;
        CDROM_REG0 = 0;
        CDROM_REG1 = CDL_SEEKL;
        for (uint8_t wanted = 3; wanted >= 2; wanted--) {
            waitCDRomIRQ();
            if (ackCDRomCause() != wanted) return 0;
            discardResponse();
        }
        if (!setLoc(0, 0x05, 0x46)) return 0;

        initializeTime();
        CDROM_REG0 = 0;
        CDROM_REG1 = readCommand;
        waitCDRomIRQ();
        if (ackCDRomCause() != 3) return 0;
        discardResponse();
        *bitAt = *sectorAt = 0;
        uint32_t asked = 0;
        int waiting = 0;
        while (!*sectorAt) {
            uint32_t t = updateTime();
            if (t > 1000000) return 0;
            if (!waiting && !*bitAt && ((t - asked) > 1000)) {
                CDROM_REG0 = 0;
                CDROM_REG1 = CDL_NOP;
                asked = t;
                waiting = 1;
            }
            if ((IREG & IRQ_CDROM) == 0) continue;
            IREG &= ~IRQ_CDROM;
            uint8_t response[16];
            uint8_t cause = ackCDRomCause();
            readResponse(response);
            if (cause == 1) {
                *sectorAt = t;
            } else if (cause == 3) {
                waiting = 0;
                if (response[0] & 0x20) *bitAt = asked;
            } else {
                return 0;
            }
        }
        CDROM_REG0 = 0;
        CDROM_REG1 = CDL_PAUSE;
        uint8_t cause;
        do {
            waitCDRomIRQ();
            cause = ackCDRomCause();
            discardResponse();
        } while ((cause == 1) || (cause == 3));
        return cause == 2;
    }
)

CESTER_MAYBE_TEST(readSRightAfterSeekL, test_instances,
    cester_assert_true(resetCDRom());
    cester_assert_true(setMode(0xa0));
    unsigned good = 0;
    for (unsigned i = 0; i < 12; i++) {
        uint32_t readBit;
        uint32_t first;
        if (!readAfterSeek(CDL_READS, &readBit, &first)) break;
        ramsyscall_printf("ReadS right after seekL: read bit at %ius, first sector at %ius\n", readBit, first);
        int thisTurn = (first > 4000) && (first < 16000);
        int nextTurn = (first > 64000) && (first < 82000);
        if ((thisTurn || nextTurn) && readBit && ((first - readBit) < 7000)) good++;
    }
    cester_assert_uint_eq(12, good);
)
