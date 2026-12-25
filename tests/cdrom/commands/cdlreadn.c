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

CESTER_TEST(cdlReadN1x, test_instances,
    int resetDone = resetCDRom();
    if (!resetDone) {
        cester_assert_true(resetDone);
        return;
    }

    int setLocDone = setLoc(0, 2, 0x16);
    if (!setLocDone) {
        cester_assert_true(setLocDone);
        return;
    }

    initializeTime();
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_READN;
    uint32_t ackTime1 = waitCDRomIRQ();
    uint8_t cause1 = ackCDRomCause();
    uint8_t ctrl1 = CDROM_REG0 & ~3;
    uint8_t response1[16];
    uint8_t responseSize1 = readResponse(response1);
    uint8_t ctrl2 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause1b = CDROM_REG3_UC;

    uint32_t readyTime = waitCDRomIRQ() - ackTime1;
    uint8_t cause2 = ackCDRomCause();
    uint8_t ctrl3 = CDROM_REG0 & ~3;
    uint8_t response2[16];
    uint8_t responseSize2 = readResponse(response2);
    uint8_t ctrl4 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause2b = CDROM_REG3_UC;

    initializeTime();
    uint8_t sector[2048];
    uint32_t size = 0;

    CDROM_REG0 = 0;
    CDROM_REG3 = 0x80;

    while ((CDROM_REG0 & 0x40) == 0);
    while (((CDROM_REG0 & 0x40) != 0) && (size < 6)) {
        sector[size++] = CDROM_REG2;
    }
    CDROM_REG3 = 0;
    uint32_t readTime = updateTime();

    initializeTime();
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_PAUSE;
    uint32_t ackTime2 = waitCDRomIRQ();
    uint8_t cause3 = ackCDRomCause();
    uint8_t ctrl5 = CDROM_REG0 & ~3;
    uint8_t response3[16];
    uint8_t responseSize3 = readResponse(response3);
    uint8_t ctrl6 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause3b = CDROM_REG3_UC;

    uint32_t completeTime = waitCDRomIRQ() - ackTime2;
    uint8_t cause4 = ackCDRomCause();
    uint8_t ctrl7 = CDROM_REG0 & ~3;
    uint8_t response4[16];
    uint8_t responseSize4 = readResponse(response4);
    uint8_t ctrl8 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause4b = CDROM_REG3_UC;

    cester_assert_uint_eq(3, cause1);
    cester_assert_uint_eq(0xe0, cause1b);
    cester_assert_uint_eq(1, cause2);
    cester_assert_uint_eq(0xe0, cause2b);
    cester_assert_uint_eq(3, cause3);
    cester_assert_uint_eq(0xe0, cause3b);
    cester_assert_uint_eq(2, cause4);
    cester_assert_uint_eq(0xe0, cause4b);
    cester_assert_uint_eq(0x38, ctrl1);
    cester_assert_uint_eq(0x18, ctrl2);
    cester_assert_uint_eq(0x38, ctrl3);
    cester_assert_uint_eq(0x18, ctrl4);
    cester_assert_uint_eq(0x38, ctrl5);
    cester_assert_uint_eq(0x18, ctrl6);
    cester_assert_uint_eq(0x38, ctrl7);
    cester_assert_uint_eq(0x18, ctrl8);
    cester_assert_uint_eq(2, response1[0]);
    cester_assert_uint_eq(1, responseSize1);
    cester_assert_uint_eq(0x22, response2[0]);
    cester_assert_uint_eq(1, responseSize2);
    cester_assert_uint_eq(0x22, response3[0]);
    cester_assert_uint_eq(1, responseSize3);
    cester_assert_uint_eq(2, response4[0]);
    cester_assert_uint_eq(1, responseSize4);
    cester_assert_uint_ge(ackTime1, 500);
    cester_assert_uint_lt(ackTime1, 7000);
    cester_assert_uint_ge(ackTime2, 500);
    cester_assert_uint_lt(ackTime2, 7000);
    // Pausing at 1x is ~70ms
    cester_assert_uint_ge(completeTime, 65000);
    cester_assert_uint_eq(1, sector[0]);
    cester_assert_uint_eq('C', sector[1]);
    cester_assert_uint_eq('D', sector[2]);
    cester_assert_uint_eq('0', sector[3]);
    cester_assert_uint_eq('0', sector[4]);
    cester_assert_uint_eq('1', sector[5]);
    cester_assert_uint_eq(6, size);
    ramsyscall_printf("Basic single 6 bytes readN @1x at 00:02:16, ack1 in %ius, ready in %ius, read in %ius, ack2 in %ius, complete in %ius\n", ackTime1, readyTime, readTime, ackTime2, completeTime);
)

CESTER_TEST(cdlReadN1xwithDMA, test_instances,
    int resetDone = resetCDRom();
    if (!resetDone) {
        cester_assert_true(resetDone);
        return;
    }

    int setLocDone = setLoc(0, 2, 0x16);
    if (!setLocDone) {
        cester_assert_true(setLocDone);
        return;
    }

    initializeTime();
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_READN;
    uint32_t ackTime1 = waitCDRomIRQ();
    uint8_t cause1 = ackCDRomCause();
    uint8_t ctrl1 = CDROM_REG0 & ~3;
    uint8_t response1[16];
    uint8_t responseSize1 = readResponse(response1);
    uint8_t ctrl2 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause1b = CDROM_REG3_UC;

    uint32_t readyTime = waitCDRomIRQ() - ackTime1;
    uint8_t cause2 = ackCDRomCause();
    uint8_t ctrl3 = CDROM_REG0 & ~3;
    uint8_t response2[16];
    uint8_t responseSize2 = readResponse(response2);
    uint8_t ctrl4 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause2b = CDROM_REG3_UC;

    initializeTime();
    uint8_t sector[2048];

    CDROM_REG0 = 0;
    CDROM_REG3 = 0x80;

    uint32_t dicr = DICR;
    dicr &= 0x00ffffff;
    dicr |= 0x00880000;
    DICR = dicr;
    DPCR |= 0x8000;
    DMA_CTRL[DMA_CDROM].MADR = (uintptr_t)sector;
    DMA_CTRL[DMA_CDROM].BCR = (2048 >> 2) | 0x10000;
    DMA_CTRL[DMA_CDROM].CHCR = 0x11000000;

    while ((DMA_CTRL[DMA_CDROM].CHCR & 0x01000000) != 0);
    dicr = DICR;
    dicr &= 0x00ffffff;
    dicr |= 0x88000000;
    DICR = dicr;
    CDROM_REG3 = 0;
    uint32_t readTime = updateTime();

    initializeTime();
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_PAUSE;
    uint32_t ackTime2 = waitCDRomIRQ();
    uint8_t cause3 = ackCDRomCause();
    uint8_t ctrl5 = CDROM_REG0 & ~3;
    uint8_t response3[16];
    uint8_t responseSize3 = readResponse(response3);
    uint8_t ctrl6 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause3b = CDROM_REG3_UC;

    uint32_t completeTime = waitCDRomIRQ() - ackTime2;
    uint8_t cause4 = ackCDRomCause();
    uint8_t ctrl7 = CDROM_REG0 & ~3;
    uint8_t response4[16];
    uint8_t responseSize4 = readResponse(response4);
    uint8_t ctrl8 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause4b = CDROM_REG3_UC;

    cester_assert_uint_eq(3, cause1);
    cester_assert_uint_eq(0xe0, cause1b);
    cester_assert_uint_eq(1, cause2);
    cester_assert_uint_eq(0xe0, cause2b);
    cester_assert_uint_eq(3, cause3);
    cester_assert_uint_eq(0xe0, cause3b);
    cester_assert_uint_eq(2, cause4);
    cester_assert_uint_eq(0xe0, cause4b);
    cester_assert_uint_eq(0x38, ctrl1);
    cester_assert_uint_eq(0x18, ctrl2);
    cester_assert_uint_eq(0x38, ctrl3);
    cester_assert_uint_eq(0x18, ctrl4);
    cester_assert_uint_eq(0x38, ctrl5);
    cester_assert_uint_eq(0x18, ctrl6);
    cester_assert_uint_eq(0x38, ctrl7);
    cester_assert_uint_eq(0x18, ctrl8);
    cester_assert_uint_eq(2, response1[0]);
    cester_assert_uint_eq(1, responseSize1);
    cester_assert_uint_eq(0x22, response2[0]);
    cester_assert_uint_eq(1, responseSize2);
    cester_assert_uint_eq(0x22, response3[0]);
    cester_assert_uint_eq(1, responseSize3);
    cester_assert_uint_eq(2, response4[0]);
    cester_assert_uint_eq(1, responseSize4);
    cester_assert_uint_ge(ackTime1, 500);
    cester_assert_uint_lt(ackTime1, 7000);
    cester_assert_uint_ge(ackTime2, 500);
    cester_assert_uint_lt(ackTime2, 7000);
    // Pausing at 1x is ~70ms
    cester_assert_uint_ge(completeTime, 65000);
    cester_assert_uint_eq(1, sector[0]);
    cester_assert_uint_eq('C', sector[1]);
    cester_assert_uint_eq('D', sector[2]);
    cester_assert_uint_eq('0', sector[3]);
    cester_assert_uint_eq('0', sector[4]);
    cester_assert_uint_eq('1', sector[5]);
    ramsyscall_printf("Basic single full sector readN @1x with DMA at 00:02:16, ack1 in %ius, ready in %ius, read in %ius, ack2 in %ius, complete in %ius\n", ackTime1, readyTime, readTime, ackTime2, completeTime);
)

CESTER_TEST(cdlReadN2x, test_instances,
    int resetDone = resetCDRom();
    if (!resetDone) {
        cester_assert_true(resetDone);
        return;
    }

    int setModeDone = setMode(0x80);
    if (!setModeDone) {
        cester_assert_true(setModeDone);
        return;
    }

    int setLocDone = setLoc(0, 2, 0x16);
    if (!setLocDone) {
        cester_assert_true(setLocDone);
        return;
    }

    initializeTime();
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_READN;
    uint32_t ackTime1 = waitCDRomIRQ();
    uint8_t cause1 = ackCDRomCause();
    uint8_t ctrl1 = CDROM_REG0 & ~3;
    uint8_t response1[16];
    uint8_t responseSize1 = readResponse(response1);
    uint8_t ctrl2 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause1b = CDROM_REG3_UC;

    uint32_t readyTime = waitCDRomIRQ() - ackTime1;
    uint8_t cause2 = ackCDRomCause();
    uint8_t ctrl3 = CDROM_REG0 & ~3;
    uint8_t response2[16];
    uint8_t responseSize2 = readResponse(response2);
    uint8_t ctrl4 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause2b = CDROM_REG3_UC;

    initializeTime();
    uint8_t sector[2048];
    uint32_t size = 0;

    CDROM_REG0 = 0;
    CDROM_REG3 = 0x80;

    while ((CDROM_REG0 & 0x40) == 0);
    while (((CDROM_REG0 & 0x40) != 0) && (size < 6)) {
        sector[size++] = CDROM_REG2;
    }
    CDROM_REG3 = 0;
    uint32_t readTime = updateTime();

    initializeTime();
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_PAUSE;
    uint32_t ackTime2 = waitCDRomIRQ();
    uint8_t cause3 = ackCDRomCause();
    uint8_t ctrl5 = CDROM_REG0 & ~3;
    uint8_t response3[16];
    uint8_t responseSize3 = readResponse(response3);
    uint8_t ctrl6 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause3b = CDROM_REG3_UC;

    uint32_t completeTime = waitCDRomIRQ() - ackTime2;
    uint8_t cause4 = ackCDRomCause();
    uint8_t ctrl7 = CDROM_REG0 & ~3;
    uint8_t response4[16];
    uint8_t responseSize4 = readResponse(response4);
    uint8_t ctrl8 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause4b = CDROM_REG3_UC;

    cester_assert_uint_eq(3, cause1);
    cester_assert_uint_eq(0xe0, cause1b);
    cester_assert_uint_eq(1, cause2);
    cester_assert_uint_eq(0xe0, cause2b);
    cester_assert_uint_eq(3, cause3);
    cester_assert_uint_eq(0xe0, cause3b);
    cester_assert_uint_eq(2, cause4);
    cester_assert_uint_eq(0xe0, cause4b);
    cester_assert_uint_eq(0x38, ctrl1);
    cester_assert_uint_eq(0x18, ctrl2);
    cester_assert_uint_eq(0x38, ctrl3);
    cester_assert_uint_eq(0x18, ctrl4);
    cester_assert_uint_eq(0x38, ctrl5);
    cester_assert_uint_eq(0x18, ctrl6);
    cester_assert_uint_eq(0x38, ctrl7);
    cester_assert_uint_eq(0x18, ctrl8);
    cester_assert_uint_eq(2, response1[0]);
    cester_assert_uint_eq(1, responseSize1);
    cester_assert_uint_eq(0x22, response2[0]);
    cester_assert_uint_eq(1, responseSize2);
    cester_assert_uint_eq(0x22, response3[0]);
    cester_assert_uint_eq(1, responseSize3);
    cester_assert_uint_eq(2, response4[0]);
    cester_assert_uint_eq(1, responseSize4);
    cester_assert_uint_ge(ackTime1, 500);
    cester_assert_uint_lt(ackTime1, 7000);
    cester_assert_uint_ge(ackTime2, 500);
    cester_assert_uint_lt(ackTime2, 7000);
    // Switching speed is roughly 650ms for the speed up,
    // and then this also contains the seeking time, and
    // the time to read the first sector, which is 6.66ms
    cester_assert_uint_ge(readyTime, 500000);
    // Pausing at 2x is ~35ms
    cester_assert_uint_ge(completeTime, 32500);
    cester_assert_uint_eq(1, sector[0]);
    cester_assert_uint_eq('C', sector[1]);
    cester_assert_uint_eq('D', sector[2]);
    cester_assert_uint_eq('0', sector[3]);
    cester_assert_uint_eq('0', sector[4]);
    cester_assert_uint_eq('1', sector[5]);
    cester_assert_uint_eq(6, size);
    ramsyscall_printf("Basic single 6 bytes readN @2x at 00:02:16, ack1 in %ius, ready in %ius, read in %ius, ack2 in %ius, complete in %ius\n", ackTime1, readyTime, readTime, ackTime2, completeTime);
)

CESTER_TEST(cdlReadN2xwithDMA, test_instances,
    int resetDone = resetCDRom();
    if (!resetDone) {
        cester_assert_true(resetDone);
        return;
    }

    int setModeDone = setMode(0x80);
    if (!setModeDone) {
        cester_assert_true(setModeDone);
        return;
    }

    int setLocDone = setLoc(0, 2, 0x16);
    if (!setLocDone) {
        cester_assert_true(setLocDone);
        return;
    }

    initializeTime();
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_READN;
    uint32_t ackTime1 = waitCDRomIRQ();
    uint8_t cause1 = ackCDRomCause();
    uint8_t ctrl1 = CDROM_REG0 & ~3;
    uint8_t response1[16];
    uint8_t responseSize1 = readResponse(response1);
    uint8_t ctrl2 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause1b = CDROM_REG3_UC;

    uint32_t readyTime = waitCDRomIRQ() - ackTime1;
    uint8_t cause2 = ackCDRomCause();
    uint8_t ctrl3 = CDROM_REG0 & ~3;
    uint8_t response2[16];
    uint8_t responseSize2 = readResponse(response2);
    uint8_t ctrl4 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause2b = CDROM_REG3_UC;

    initializeTime();
    uint8_t sector[2048];

    CDROM_REG0 = 0;
    CDROM_REG3 = 0x80;

    uint32_t dicr = DICR;
    dicr &= 0x00ffffff;
    dicr |= 0x00880000;
    DICR = dicr;
    DPCR |= 0x8000;
    DMA_CTRL[DMA_CDROM].MADR = (uintptr_t)sector;
    DMA_CTRL[DMA_CDROM].BCR = (2048 >> 2) | 0x10000;
    DMA_CTRL[DMA_CDROM].CHCR = 0x11000000;

    while ((DMA_CTRL[DMA_CDROM].CHCR & 0x01000000) != 0);
    dicr = DICR;
    dicr &= 0x00ffffff;
    dicr |= 0x88000000;
    DICR = dicr;
    CDROM_REG3 = 0;
    uint32_t readTime = updateTime();

    initializeTime();
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_PAUSE;
    uint32_t ackTime2 = waitCDRomIRQ();
    uint8_t cause3 = ackCDRomCause();
    uint8_t ctrl5 = CDROM_REG0 & ~3;
    uint8_t response3[16];
    uint8_t responseSize3 = readResponse(response3);
    uint8_t ctrl6 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause3b = CDROM_REG3_UC;

    uint32_t completeTime = waitCDRomIRQ() - ackTime2;
    uint8_t cause4 = ackCDRomCause();
    uint8_t ctrl7 = CDROM_REG0 & ~3;
    uint8_t response4[16];
    uint8_t responseSize4 = readResponse(response4);
    uint8_t ctrl8 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause4b = CDROM_REG3_UC;

    cester_assert_uint_eq(3, cause1);
    cester_assert_uint_eq(0xe0, cause1b);
    cester_assert_uint_eq(1, cause2);
    cester_assert_uint_eq(0xe0, cause2b);
    cester_assert_uint_eq(3, cause3);
    cester_assert_uint_eq(0xe0, cause3b);
    cester_assert_uint_eq(2, cause4);
    cester_assert_uint_eq(0xe0, cause4b);
    cester_assert_uint_eq(0x38, ctrl1);
    cester_assert_uint_eq(0x18, ctrl2);
    cester_assert_uint_eq(0x38, ctrl3);
    cester_assert_uint_eq(0x18, ctrl4);
    cester_assert_uint_eq(0x38, ctrl5);
    cester_assert_uint_eq(0x18, ctrl6);
    cester_assert_uint_eq(0x38, ctrl7);
    cester_assert_uint_eq(0x18, ctrl8);
    cester_assert_uint_eq(2, response1[0]);
    cester_assert_uint_eq(1, responseSize1);
    cester_assert_uint_eq(0x22, response2[0]);
    cester_assert_uint_eq(1, responseSize2);
    cester_assert_uint_eq(0x22, response3[0]);
    cester_assert_uint_eq(1, responseSize3);
    cester_assert_uint_eq(2, response4[0]);
    cester_assert_uint_eq(1, responseSize4);
    cester_assert_uint_ge(ackTime1, 500);
    cester_assert_uint_lt(ackTime1, 7000);
    cester_assert_uint_ge(ackTime2, 500);
    cester_assert_uint_lt(ackTime2, 7000);
    // Switching speed is roughly 650ms for the speed up,
    // and then this also contains the seeking time, and
    // the time to read the first sector, which is 6.66ms
    cester_assert_uint_ge(readyTime, 500000);
    // Pausing at 2x is ~35ms
    cester_assert_uint_ge(completeTime, 32500);
    cester_assert_uint_eq(1, sector[0]);
    cester_assert_uint_eq('C', sector[1]);
    cester_assert_uint_eq('D', sector[2]);
    cester_assert_uint_eq('0', sector[3]);
    cester_assert_uint_eq('0', sector[4]);
    cester_assert_uint_eq('1', sector[5]);
    ramsyscall_printf("Basic single full sector readN @2x with DMA at 00:02:16, ack1 in %ius, ready in %ius, read in %ius, ack2 in %ius, complete in %ius\n", ackTime1, readyTime, readTime, ackTime2, completeTime);
)

CESTER_TEST(cdlReadN2xwithDMAMode02, test_instances,
    int resetDone = resetCDRom();
    if (!resetDone) {
        cester_assert_true(resetDone);
        return;
    }

    int setModeDone = setMode(0xa0);
    if (!setModeDone) {
        cester_assert_true(setModeDone);
        return;
    }

    int setLocDone = setLoc(0, 2, 0x16);
    if (!setLocDone) {
        cester_assert_true(setLocDone);
        return;
    }

    initializeTime();
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_READN;
    uint32_t ackTime1 = waitCDRomIRQ();
    uint8_t cause1 = ackCDRomCause();
    uint8_t ctrl1 = CDROM_REG0 & ~3;
    uint8_t response1[16];
    uint8_t responseSize1 = readResponse(response1);
    uint8_t ctrl2 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause1b = CDROM_REG3_UC;

    uint32_t readyTime = waitCDRomIRQ() - ackTime1;
    uint8_t cause2 = ackCDRomCause();
    uint8_t ctrl3 = CDROM_REG0 & ~3;
    uint8_t response2[16];
    uint8_t responseSize2 = readResponse(response2);
    uint8_t ctrl4 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause2b = CDROM_REG3_UC;

    initializeTime();
    uint8_t sector[2340];

    CDROM_REG0 = 0;
    CDROM_REG3 = 0x80;

    uint32_t dicr = DICR;
    dicr &= 0x00ffffff;
    dicr |= 0x00880000;
    DICR = dicr;
    DPCR |= 0x8000;
    DMA_CTRL[DMA_CDROM].MADR = (uintptr_t)sector;
    DMA_CTRL[DMA_CDROM].BCR = (2340 >> 2) | 0x10000;
    DMA_CTRL[DMA_CDROM].CHCR = 0x11000000;

    while ((DMA_CTRL[DMA_CDROM].CHCR & 0x01000000) != 0);
    dicr = DICR;
    dicr &= 0x00ffffff;
    dicr |= 0x88000000;
    DICR = dicr;
    CDROM_REG3 = 0;
    uint32_t readTime = updateTime();

    initializeTime();
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_PAUSE;
    uint32_t ackTime2 = waitCDRomIRQ();
    uint8_t cause3 = ackCDRomCause();
    uint8_t ctrl5 = CDROM_REG0 & ~3;
    uint8_t response3[16];
    uint8_t responseSize3 = readResponse(response3);
    uint8_t ctrl6 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause3b = CDROM_REG3_UC;

    uint32_t completeTime = waitCDRomIRQ() - ackTime2;
    uint8_t cause4 = ackCDRomCause();
    uint8_t ctrl7 = CDROM_REG0 & ~3;
    uint8_t response4[16];
    uint8_t responseSize4 = readResponse(response4);
    uint8_t ctrl8 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause4b = CDROM_REG3_UC;

    cester_assert_uint_eq(3, cause1);
    cester_assert_uint_eq(0xe0, cause1b);
    cester_assert_uint_eq(1, cause2);
    cester_assert_uint_eq(0xe0, cause2b);
    cester_assert_uint_eq(3, cause3);
    cester_assert_uint_eq(0xe0, cause3b);
    cester_assert_uint_eq(2, cause4);
    cester_assert_uint_eq(0xe0, cause4b);
    cester_assert_uint_eq(0x38, ctrl1);
    cester_assert_uint_eq(0x18, ctrl2);
    cester_assert_uint_eq(0x38, ctrl3);
    cester_assert_uint_eq(0x18, ctrl4);
    cester_assert_uint_eq(0x38, ctrl5);
    cester_assert_uint_eq(0x18, ctrl6);
    cester_assert_uint_eq(0x38, ctrl7);
    cester_assert_uint_eq(0x18, ctrl8);
    cester_assert_uint_eq(2, response1[0]);
    cester_assert_uint_eq(1, responseSize1);
    cester_assert_uint_eq(0x22, response2[0]);
    cester_assert_uint_eq(1, responseSize2);
    cester_assert_uint_eq(0x22, response3[0]);
    cester_assert_uint_eq(1, responseSize3);
    cester_assert_uint_eq(2, response4[0]);
    cester_assert_uint_eq(1, responseSize4);
    cester_assert_uint_ge(ackTime1, 500);
    cester_assert_uint_lt(ackTime1, 7000);
    cester_assert_uint_ge(ackTime2, 500);
    cester_assert_uint_lt(ackTime2, 7000);
    // Switching speed is roughly 650ms for the speed up,
    // and then this also contains the seeking time, and
    // the time to read the first sector, which is 6.66ms
    cester_assert_uint_ge(readyTime, 500000);
    // Pausing at 2x is ~35ms
    cester_assert_uint_ge(completeTime, 32500);
    cester_assert_uint_eq(0x00, sector[0]);
    cester_assert_uint_eq(0x02, sector[1]);
    cester_assert_uint_eq(0x16, sector[2]);
    cester_assert_uint_eq(0x02, sector[3]);
    cester_assert_uint_eq(0x00, sector[4]);
    cester_assert_uint_eq(0x00, sector[5]);
    cester_assert_uint_eq(0x08, sector[6]);
    cester_assert_uint_eq(0x00, sector[7]);
    cester_assert_uint_eq(0x00, sector[8]);
    cester_assert_uint_eq(0x00, sector[9]);
    cester_assert_uint_eq(0x08, sector[10]);
    cester_assert_uint_eq(0x00, sector[11]);
    cester_assert_uint_eq(1, sector[12]);
    cester_assert_uint_eq('C', sector[13]);
    cester_assert_uint_eq('D', sector[14]);
    cester_assert_uint_eq('0', sector[15]);
    cester_assert_uint_eq('0', sector[16]);
    cester_assert_uint_eq('1', sector[17]);
    ramsyscall_printf("Basic single full sector readN @2x in 2340 mode with DMA at 00:02:16, ack1 in %ius, ready in %ius, read in %ius, ack2 in %ius, complete in %ius\n", ackTime1, readyTime, readTime, ackTime2, completeTime);
)

// A DMA running 16 bytes past the end of a 924h byte sector. The bytes after the sector are
// expected to repeat the byte at [924h-4].
CESTER_TEST(cdlReadN2xDMAOverread924, test_instances,
    int resetDone = resetCDRom();
    if (!resetDone) {
        cester_assert_true(resetDone);
        return;
    }

    int setModeDone = setMode(0xa0);
    if (!setModeDone) {
        cester_assert_true(setModeDone);
        return;
    }

    int setLocDone = setLoc(0, 2, 0x16);
    if (!setLocDone) {
        cester_assert_true(setLocDone);
        return;
    }

    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_READN;
    waitCDRomIRQ();
    uint8_t cause1 = ackCDRomCause();
    uint8_t response1[16];
    readResponse(response1);
    CDROM_REG0 = 1;

    waitCDRomIRQ();
    uint8_t cause2 = ackCDRomCause();
    uint8_t response2[16];
    readResponse(response2);
    CDROM_REG0 = 1;

    uint8_t sector[2340 + 16];
    for (unsigned i = 0; i < sizeof(sector); i++) sector[i] = 0x5a;

    CDROM_REG0 = 0;
    CDROM_REG3 = 0x80;

    uint32_t dicr = DICR;
    dicr &= 0x00ffffff;
    dicr |= 0x00880000;
    DICR = dicr;
    DPCR |= 0x8000;
    DMA_CTRL[DMA_CDROM].MADR = (uintptr_t)sector;
    DMA_CTRL[DMA_CDROM].BCR = (sizeof(sector) >> 2) | 0x10000;
    DMA_CTRL[DMA_CDROM].CHCR = 0x11000000;

    while ((DMA_CTRL[DMA_CDROM].CHCR & 0x01000000) != 0);
    dicr = DICR;
    dicr &= 0x00ffffff;
    dicr |= 0x88000000;
    DICR = dicr;
    CDROM_REG3 = 0;

    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_PAUSE;
    waitCDRomIRQ();
    ackCDRomCause();
    uint8_t response3[16];
    readResponse(response3);
    CDROM_REG0 = 1;
    waitCDRomIRQ();
    ackCDRomCause();
    uint8_t response4[16];
    readResponse(response4);
    CDROM_REG0 = 1;

    cester_assert_uint_eq(3, cause1);
    cester_assert_uint_eq(1, cause2);
    cester_assert_uint_eq(0x16, sector[2]);
    cester_assert_uint_eq('C', sector[13]);
    uint8_t padding = sector[0x920];
    // The canary must differ from the padding byte, or a DMA that stops at the end passes.
    cester_assert_uint_ne(0x5a, padding);
    unsigned mismatches = 0;
    for (unsigned i = 2340; i < sizeof(sector); i++) {
        if (sector[i] != padding) mismatches++;
    }
    cester_assert_uint_eq(0, mismatches);
    ramsyscall_printf("924h sector over-read: [920h]=%02x, after the end %02x %02x %02x %02x ... %02x\n", padding,
                      sector[2340], sector[2341], sector[2342], sector[2343], sector[sizeof(sector) - 1]);
)

// Same, for an 800h byte sector: the bytes after it are expected to repeat the byte at [800h-8].
// That byte is 1Fh in the sector read here, LBA 100016, whatever license the disc carries: it
// is in the pattern of create-test-iso.lua's EDC/ECC arms. So padding and zero fill differ.
CESTER_TEST(cdlReadN2xDMAOverread800, test_instances,
    int resetDone = resetCDRom();
    if (!resetDone) {
        cester_assert_true(resetDone);
        return;
    }

    int setModeDone = setMode(0x80);
    if (!setModeDone) {
        cester_assert_true(setModeDone);
        return;
    }

    int setLocDone = setLoc(0x22, 0x15, 0x41);
    if (!setLocDone) {
        cester_assert_true(setLocDone);
        return;
    }

    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_READN;
    waitCDRomIRQ();
    uint8_t cause1 = ackCDRomCause();
    uint8_t response1[16];
    readResponse(response1);
    CDROM_REG0 = 1;

    waitCDRomIRQ();
    uint8_t cause2 = ackCDRomCause();
    uint8_t response2[16];
    readResponse(response2);
    CDROM_REG0 = 1;

    uint8_t sector[2048 + 16];
    for (unsigned i = 0; i < sizeof(sector); i++) sector[i] = 0x5a;

    CDROM_REG0 = 0;
    CDROM_REG3 = 0x80;

    uint32_t dicr = DICR;
    dicr &= 0x00ffffff;
    dicr |= 0x00880000;
    DICR = dicr;
    DPCR |= 0x8000;
    DMA_CTRL[DMA_CDROM].MADR = (uintptr_t)sector;
    DMA_CTRL[DMA_CDROM].BCR = (sizeof(sector) >> 2) | 0x10000;
    DMA_CTRL[DMA_CDROM].CHCR = 0x11000000;

    while ((DMA_CTRL[DMA_CDROM].CHCR & 0x01000000) != 0);
    dicr = DICR;
    dicr &= 0x00ffffff;
    dicr |= 0x88000000;
    DICR = dicr;
    CDROM_REG3 = 0;

    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_PAUSE;
    waitCDRomIRQ();
    ackCDRomCause();
    uint8_t response3[16];
    readResponse(response3);
    CDROM_REG0 = 1;
    waitCDRomIRQ();
    ackCDRomCause();
    uint8_t response4[16];
    readResponse(response4);
    CDROM_REG0 = 1;

    cester_assert_uint_eq(3, cause1);
    cester_assert_uint_eq(1, cause2);
    // The LBA, from the start of the same pattern: the drive is where the test wants it.
    cester_assert_uint_eq(0xb0, sector[0]);
    cester_assert_uint_eq(0x86, sector[1]);
    cester_assert_uint_eq(0x01, sector[2]);
    cester_assert_uint_eq(0x1f, sector[0x7f8]);
    uint8_t padding = sector[0x7f8];
    // The canary must differ from the padding byte, or a DMA that stops at the end passes.
    cester_assert_uint_ne(0x5a, padding);
    unsigned mismatches = 0;
    for (unsigned i = 2048; i < sizeof(sector); i++) {
        if (sector[i] != padding) mismatches++;
    }
    cester_assert_uint_eq(0, mismatches);
    ramsyscall_printf("800h sector over-read: [7f8h]=%02x, after the end %02x %02x %02x %02x ... %02x\n", padding,
                      sector[2048], sector[2049], sector[2050], sector[2051], sector[sizeof(sector) - 1]);
)

CESTER_TEST(cdlReadN2xRunaway, test_instances,
    int resetDone = resetCDRom();
    if (!resetDone) {
        cester_assert_true(resetDone);
        return;
    }

    int setModeDone = setMode(0x80);
    if (!setModeDone) {
        cester_assert_true(setModeDone);
        return;
    }

    int setLocDone = setLoc(0, 2, 0x16);
    if (!setLocDone) {
        cester_assert_true(setLocDone);
        return;
    }

    initializeTime();
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_READN;
    uint32_t ackTime1 = waitCDRomIRQ();
    uint8_t cause1 = ackCDRomCause();
    uint8_t ctrl1 = CDROM_REG0 & ~3;
    uint8_t response1[16];
    uint8_t responseSize1 = readResponse(response1);
    uint8_t ctrl2 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause1b = CDROM_REG3_UC;

    uint32_t readyTime = waitCDRomIRQ() - ackTime1;
    uint8_t cause2 = ackCDRomCause();
    uint8_t ctrl3 = CDROM_REG0 & ~3;
    uint8_t response2[16];
    uint8_t responseSize2 = readResponse(response2);
    uint8_t ctrl4 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause2b = CDROM_REG3_UC;

    initializeTime();
    uint8_t sector[2048];
    uint32_t size = 0;

    CDROM_REG0 = 0;
    CDROM_REG3 = 0x80;
    while ((CDROM_REG0 & 0x40) == 0);
    while (((CDROM_REG0 & 0x40) != 0) && (size < 6)) {
        sector[size++] = CDROM_REG2;
    }
    uint32_t readTime = updateTime();

    initializeTime();
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_PAUSE;
    uint32_t ackTime2 = waitCDRomIRQ();
    uint8_t cause3 = ackCDRomCause();
    uint8_t ctrl5 = CDROM_REG0 & ~3;
    uint8_t response3[16];
    uint8_t responseSize3 = readResponse(response3);
    uint8_t ctrl6 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause3b = CDROM_REG3_UC;

    uint32_t completeTime = waitCDRomIRQ() - ackTime2;
    uint8_t cause4 = ackCDRomCause();
    uint8_t ctrl7 = CDROM_REG0 & ~3;
    uint8_t response4[16];
    uint8_t responseSize4 = readResponse(response4);
    uint8_t ctrl8 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause4b = CDROM_REG3_UC;
    CDROM_REG0 = 0;
    CDROM_REG3 = 0;

    cester_assert_uint_eq(3, cause1);
    cester_assert_uint_eq(0xe0, cause1b);
    cester_assert_uint_eq(1, cause2);
    cester_assert_uint_eq(0xe0, cause2b);
    cester_assert_uint_eq(3, cause3);
    cester_assert_uint_eq(0xe0, cause3b);
    cester_assert_uint_eq(2, cause4);
    cester_assert_uint_eq(0xe0, cause4b);
    cester_assert_uint_eq(0x38, ctrl1);
    cester_assert_uint_eq(0x18, ctrl2);
    cester_assert_uint_eq(0x38, ctrl3);
    cester_assert_uint_eq(0x18, ctrl4);
    cester_assert_uint_eq(0x78, ctrl5);
    cester_assert_uint_eq(0x58, ctrl6);
    cester_assert_uint_eq(0x78, ctrl7);
    cester_assert_uint_eq(0x58, ctrl8);
    cester_assert_uint_eq(2, response1[0]);
    cester_assert_uint_eq(1, responseSize1);
    cester_assert_uint_eq(0x22, response2[0]);
    cester_assert_uint_eq(1, responseSize2);
    cester_assert_uint_eq(0x22, response3[0]);
    cester_assert_uint_eq(1, responseSize3);
    cester_assert_uint_eq(2, response4[0]);
    cester_assert_uint_eq(1, responseSize4);
    cester_assert_uint_ge(ackTime1, 500);
    cester_assert_uint_lt(ackTime1, 7000);
    cester_assert_uint_ge(ackTime2, 500);
    cester_assert_uint_lt(ackTime2, 7000);
    // Switching speed is roughly 650ms for the speed up,
    // and then this also contains the seeking time, and
    // the time to read the first sector, which is 6.66ms
    cester_assert_uint_ge(readyTime, 500000);
    // Pausing at 2x is ~35ms
    cester_assert_uint_ge(completeTime, 32500);
    cester_assert_uint_eq(1, sector[0]);
    cester_assert_uint_eq('C', sector[1]);
    cester_assert_uint_eq('D', sector[2]);
    cester_assert_uint_eq('0', sector[3]);
    cester_assert_uint_eq('0', sector[4]);
    cester_assert_uint_eq('1', sector[5]);
    cester_assert_uint_eq(6, size);
    ramsyscall_printf("Basic single 6 bytes readN @2x at 00:02:16, runaway read, ack1 in %ius, ready in %ius, read in %ius, ack2 in %ius, complete in %ius\n", ackTime1, readyTime, readTime, ackTime2, completeTime);
)

CESTER_TEST(cdlReadNInAudio, test_instances,
    int resetDone = resetCDRom();
    if (!resetDone) {
        cester_assert_true(resetDone);
        return;
    }

    int setLocDone = setLoc(0x70, 0x21, 0);
    if (!setLocDone) {
        cester_assert_true(setLocDone);
        return;
    }

    initializeTime();
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_READN;
    uint32_t ackTime = waitCDRomIRQ();
    uint8_t cause1 = ackCDRomCause();
    uint8_t ctrl1 = CDROM_REG0 & ~3;
    uint8_t response1[16];
    uint8_t responseSize1 = readResponse(response1);
    uint8_t ctrl2 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause1b = CDROM_REG3_UC;

    uint32_t errorTime = waitCDRomIRQ() - ackTime;
    uint8_t cause2 = ackCDRomCause();
    uint8_t ctrl3 = CDROM_REG0 & ~3;
    uint8_t response2[16];
    uint8_t responseSize2 = readResponse(response2);
    uint8_t ctrl4 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause2b = CDROM_REG3_UC;

    cester_assert_uint_eq(3, cause1);
    cester_assert_uint_eq(0xe0, cause1b);
    cester_assert_uint_eq(5, cause2);
    cester_assert_uint_eq(0xe0, cause2b);
    cester_assert_uint_eq(0x38, ctrl1);
    cester_assert_uint_eq(0x18, ctrl2);
    cester_assert_uint_eq(0x38, ctrl3);
    cester_assert_uint_eq(0x18, ctrl4);
    cester_assert_uint_eq(2, response1[0]);
    cester_assert_uint_eq(1, responseSize1);
    cester_assert_uint_eq(6, response2[0]);
    cester_assert_uint_eq(4, response2[1]);
    cester_assert_uint_eq(2, responseSize2);
    cester_assert_uint_ge(ackTime, 500);
    cester_assert_uint_lt(ackTime, 7000);
    cester_assert_uint_ge(errorTime, 4000000);
    ramsyscall_printf("Basic readN in audio track, ack in %ius, errored in %ius\n", ackTime, errorTime);
)

CESTER_TEST(cdlReadNTooFar, test_instances,
    int resetDone = resetCDRom();
    if (!resetDone) {
        cester_assert_true(resetDone);
        return;
    }

    int setLocDone = setLoc(0x80, 0, 0);
    if (!setLocDone) {
        cester_assert_true(setLocDone);
        return;
    }

    initializeTime();
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_READN;
    uint32_t ackTime = waitCDRomIRQ();
    uint8_t cause1 = ackCDRomCause();
    uint8_t ctrl1 = CDROM_REG0 & ~3;
    uint8_t response1[16];
    uint8_t responseSize1 = readResponse(response1);
    uint8_t ctrl2 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause1b = CDROM_REG3_UC;

    uint32_t errorTime = waitCDRomIRQ() - ackTime;
    uint8_t cause2 = ackCDRomCause();
    uint8_t ctrl3 = CDROM_REG0 & ~3;
    uint8_t response2[16];
    uint8_t responseSize2 = readResponse(response2);
    uint8_t ctrl4 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    uint8_t cause2b = CDROM_REG3_UC;

    cester_assert_uint_eq(3, cause1);
    cester_assert_uint_eq(0xe0, cause1b);
    cester_assert_uint_eq(5, cause2);
    cester_assert_uint_eq(0xe0, cause2b);
    cester_assert_uint_eq(0x38, ctrl1);
    cester_assert_uint_eq(0x18, ctrl2);
    cester_assert_uint_eq(0x38, ctrl3);
    cester_assert_uint_eq(0x18, ctrl4);
    cester_assert_uint_eq(2, response1[0]);
    cester_assert_uint_eq(1, responseSize1);
    cester_assert_uint_eq(6, response2[0]);
    // The drive gives up either on the seek timing out, or on finding no valid subchannel data.
    uint8_t error = response2[1];
    cester_assert_true((error == 0x10) || (error == 0x04));
    cester_assert_uint_eq(2, responseSize2);
    cester_assert_uint_ge(ackTime, 500);
    cester_assert_uint_lt(ackTime, 7000);
    cester_assert_uint_ge(errorTime, 600000);
    ramsyscall_printf("Basic readN too far, ack in %ius, errored in %ius\n", ackTime, errorTime);
)

CESTER_TEST(cdlReadN1xWithDataRequestHeld, test_instances,
    int resetDone = resetCDRom();
    if (!resetDone) {
        cester_assert_true(resetDone);
        return;
    }

    int setLocDone = setLoc(0, 2, 0x16);
    if (!setLocDone) {
        cester_assert_true(setLocDone);
        return;
    }

    // Leave BFRD set from before the read starts, as a BIOS or a driver that never
    // clears it would.
    CDROM_REG0 = 0;
    CDROM_REG3 = 0x80;
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_READN;
    waitCDRomIRQ();
    uint8_t cause1 = ackCDRomCause();
    uint8_t response[16];
    readResponse(response);
    CDROM_REG0 = 1;
    CDROM_REG3_UC;

    waitCDRomIRQ();
    uint8_t cause2 = ackCDRomCause();
    readResponse(response);
    uint8_t ctrl1 = CDROM_REG0 & ~3;
    CDROM_REG0 = 0;
    CDROM_REG3 = 0x80;
    initializeTime();
    while (((CDROM_REG0 & 0x40) == 0) && (updateTime() < 10000));
    uint8_t ctrl2 = CDROM_REG0 & ~3;
    CDROM_REG3 = 0;
    uint8_t ctrl3 = CDROM_REG0 & ~3;

    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_PAUSE;
    waitCDRomIRQ();
    ackCDRomCause();
    readResponse(response);
    waitCDRomIRQ();
    ackCDRomCause();
    readResponse(response);

    cester_assert_uint_eq(3, cause1);
    cester_assert_uint_eq(1, cause2);
    cester_assert_uint_eq(0x58, ctrl1);
    cester_assert_uint_eq(0x58, ctrl2);
    cester_assert_uint_eq(0x18, ctrl3);
    ramsyscall_printf("ReadN with BFRD held from before the read: ctrl after data ready 0x%02x, after BFRD rewrite 0x%02x, after BFRD clear 0x%02x\n", ctrl1, ctrl2, ctrl3);
)

CESTER_TEST(cdlReadN1xAfterInitWithDataRequestHeld, test_instances,
    // BFRD set before the CdlInit: does the init leave it set?
    CDROM_REG0 = 0;
    CDROM_REG3 = 0x80;
    int resetDone = resetCDRom();
    if (!resetDone) {
        cester_assert_true(resetDone);
        return;
    }

    int setLocDone = setLoc(0, 2, 0x16);
    if (!setLocDone) {
        cester_assert_true(setLocDone);
        return;
    }

    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_READN;
    waitCDRomIRQ();
    uint8_t cause1 = ackCDRomCause();
    uint8_t response[16];
    readResponse(response);
    CDROM_REG0 = 1;
    CDROM_REG3_UC;

    waitCDRomIRQ();
    uint8_t cause2 = ackCDRomCause();
    readResponse(response);
    uint8_t ctrl1 = CDROM_REG0 & ~3;
    CDROM_REG0 = 0;
    CDROM_REG3 = 0;

    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_PAUSE;
    waitCDRomIRQ();
    ackCDRomCause();
    readResponse(response);
    waitCDRomIRQ();
    ackCDRomCause();
    readResponse(response);

    cester_assert_uint_eq(3, cause1);
    cester_assert_uint_eq(1, cause2);
    cester_assert_uint_eq(0x58, ctrl1);
    ramsyscall_printf("ReadN with BFRD set before CdlInit: ctrl after data ready 0x%02x\n", ctrl1);
)

CESTER_TEST(cdlReadN1xNextSectorAfterReadingWholeWithDataRequestHeld, test_instances,
    int resetDone = resetCDRom();
    if (!resetDone) {
        cester_assert_true(resetDone);
        return;
    }

    int setLocDone = setLoc(0, 2, 0x16);
    if (!setLocDone) {
        cester_assert_true(setLocDone);
        return;
    }

    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_READN;
    waitCDRomIRQ();
    uint8_t cause1 = ackCDRomCause();
    uint8_t response[16];
    readResponse(response);
    CDROM_REG0 = 1;
    CDROM_REG3_UC;

    waitCDRomIRQ();
    uint8_t cause2 = ackCDRomCause();
    readResponse(response);
    CDROM_REG0 = 0;
    CDROM_REG3 = 0x80;
    initializeTime();
    while (((CDROM_REG0 & 0x40) == 0) && (updateTime() < 10000));
    unsigned count = 0;
    while (((CDROM_REG0 & 0x40) != 0) && (count < 2048)) {
        CDROM_REG2;
        count++;
    }
    uint8_t ctrl1 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    CDROM_REG3_UC;

    // BFRD is left set: does the next sector's data ready load the fifo by itself?
    waitCDRomIRQ();
    uint8_t cause3 = ackCDRomCause();
    readResponse(response);
    uint8_t ctrl2 = CDROM_REG0 & ~3;
    CDROM_REG0 = 0;
    CDROM_REG3 = 0;

    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_PAUSE;
    waitCDRomIRQ();
    ackCDRomCause();
    readResponse(response);
    waitCDRomIRQ();
    ackCDRomCause();
    readResponse(response);

    cester_assert_uint_eq(3, cause1);
    cester_assert_uint_eq(1, cause2);
    cester_assert_uint_eq(1, cause3);
    // Reading the whole sector drops the data request, so the next one stays in the buffer.
    cester_assert_uint_eq(0x18, ctrl1);
    cester_assert_uint_eq(0x18, ctrl2);
    ramsyscall_printf("ReadN, read %u bytes of sector 1 with BFRD held: ctrl after read 0x%02x, ctrl after sector 2 data ready 0x%02x\n", count, ctrl1, ctrl2);
)

CESTER_BODY(
    // Starts reading at 00:02:16 and waits for the first sector. The causes are the ones that came.
    static int firstSectorOfReadN(uint8_t causes[2]) {
        uint8_t response[16];
        if (!resetCDRom() || !setLoc(0, 2, 0x16)) return 0;
        CDROM_REG0 = 0;
        CDROM_REG1 = CDL_READN;
        for (unsigned i = 0; i < 2; i++) {
            waitCDRomIRQ();
            causes[i] = ackCDRomCause();
            readResponse(response);
        }
        return 1;
    }

    static void pauseReadN() {
        uint8_t response[16];
        CDROM_REG0 = 0;
        CDROM_REG1 = CDL_PAUSE;
        for (unsigned i = 0; i < 2; i++) {
            waitCDRomIRQ();
            ackCDRomCause();
            readResponse(response);
        }
    }
)

// The request drops at the end of the sector, so writing BFRD again is a new one and the same sector
// starts over. Writing it while the request is still set does nothing. Worms Armageddon (Europe)
// asks for more after a whole sector, and waits for DRQSTS.
CESTER_MAYBE_TEST(cdlReadN1xSameSectorAgain, test_instances,
    uint8_t causes[2];
    int started = firstSectorOfReadN(causes);
    if (!started) {
        cester_assert_true(started);
        return;
    }

    CDROM_REG0 = 0;
    CDROM_REG3 = 0x80;
    initializeTime();
    while (((CDROM_REG0 & 0x40) == 0) && (updateTime() < 10000));
    uint8_t first[8];
    for (unsigned i = 0; i < 2048; i++) {
        uint8_t b = CDROM_REG2;
        if (i < 8) first[i] = b;
    }
    uint8_t ctrl1 = CDROM_REG0 & ~3;

    CDROM_REG3 = 0x80;
    initializeTime();
    while (((CDROM_REG0 & 0x40) == 0) && (updateTime() < 1000));
    uint8_t ctrl2 = CDROM_REG0 & ~3;
    uint8_t again[8];
    for (unsigned i = 0; i < 4; i++) again[i] = CDROM_REG2;
    CDROM_REG3 = 0x80;
    for (unsigned i = 4; i < 8; i++) again[i] = CDROM_REG2;
    CDROM_REG3 = 0;

    pauseReadN();

    cester_assert_uint_eq(3, causes[0]);
    cester_assert_uint_eq(1, causes[1]);
    cester_assert_uint_eq(0x18, ctrl1);
    cester_assert_uint_eq(0x58, ctrl2);
    // The volume descriptor: 01h, "CD001", 01h, 00h.
    cester_assert_uint_eq(0x01, first[0]);
    cester_assert_uint_eq('0', first[4]);
    for (unsigned i = 0; i < 8; i++) cester_assert_uint_eq(first[i], again[i]);
    ramsyscall_printf("ReadN, same sector again: ctrl 0x%02x then 0x%02x, %02x %02x %02x %02x, then %02x %02x %02x %02x\n",
                      ctrl1, ctrl2, again[0], again[1], again[2], again[3], again[4], again[5], again[6], again[7]);
)

CESTER_TEST(cdlReadN1xNextSectorAfterReadingPartWithDataRequestHeld, test_instances,
    int resetDone = resetCDRom();
    if (!resetDone) {
        cester_assert_true(resetDone);
        return;
    }

    int setLocDone = setLoc(0, 2, 0x16);
    if (!setLocDone) {
        cester_assert_true(setLocDone);
        return;
    }

    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_READN;
    waitCDRomIRQ();
    uint8_t cause1 = ackCDRomCause();
    uint8_t response[16];
    readResponse(response);
    CDROM_REG0 = 1;
    CDROM_REG3_UC;

    waitCDRomIRQ();
    uint8_t cause2 = ackCDRomCause();
    readResponse(response);
    CDROM_REG0 = 0;
    CDROM_REG3 = 0x80;
    initializeTime();
    while (((CDROM_REG0 & 0x40) == 0) && (updateTime() < 10000));
    unsigned count = 0;
    while (((CDROM_REG0 & 0x40) != 0) && (count < 6)) {
        CDROM_REG2;
        count++;
    }
    uint8_t ctrl1 = CDROM_REG0 & ~3;
    CDROM_REG0 = 1;
    CDROM_REG3_UC;

    // BFRD is left set: does the next sector's data ready load the fifo by itself?
    waitCDRomIRQ();
    uint8_t cause3 = ackCDRomCause();
    readResponse(response);
    uint8_t ctrl2 = CDROM_REG0 & ~3;
    CDROM_REG0 = 0;
    CDROM_REG3 = 0;

    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_PAUSE;
    waitCDRomIRQ();
    ackCDRomCause();
    readResponse(response);
    waitCDRomIRQ();
    ackCDRomCause();
    readResponse(response);

    cester_assert_uint_eq(3, cause1);
    cester_assert_uint_eq(1, cause2);
    cester_assert_uint_eq(1, cause3);
    cester_assert_uint_eq(0x58, ctrl1);
    cester_assert_uint_eq(0x58, ctrl2);
    ramsyscall_printf("ReadN, read %u bytes of sector 1 with BFRD held: ctrl after read 0x%02x, ctrl after sector 2 data ready 0x%02x\n", count, ctrl1, ctrl2);
)

CESTER_BODY(
    static uint8_t s_mode10Buffer[0x930];

    // Reads the bytes the drive offers for the pending sector, up to the size of the buffer.
    static unsigned mode10ReadSector() {
        CDROM_REG0 = 0;
        CDROM_REG3 = 0x80;
        initializeTime();
        while (!(CDROM_REG0 & 0x40) && (updateTime() < 5000));
        unsigned n = 0;
        while ((CDROM_REG0 & 0x40) && (n < sizeof(s_mode10Buffer))) s_mode10Buffer[n++] = CDROM_REG2;
        CDROM_REG3 = 0;
        return n;
    }

    // Reads one sector with the given mode. Returns the cause that came for it.
    static uint8_t mode10Read(uint8_t mode, uint8_t m, uint8_t s, uint8_t f, uint8_t* stat, unsigned* size) {
        *stat = 0xff;
        *size = 0;
        __builtin_memset(s_mode10Buffer, 0xee, sizeof(s_mode10Buffer));
        if (!resetCDRom()) return 0xff;
        if (!setMode(mode)) return 0xfe;
        if (!setLoc(m, s, f)) return 0xfd;
        initializeTime();
        CDROM_REG0 = 0;
        CDROM_REG1 = CDL_READN;
        waitCDRomIRQ();
        if (ackCDRomCause() != 3) return 0xfc;
        discardResponse();
        waitCDRomIRQ();
        *size = mode10ReadSector();
        uint8_t response[16];
        uint8_t cause = ackCDRomCause();
        if (readResponse(response)) *stat = response[0];
        resetCDRom();
        return cause;
    }
)

CESTER_MAYBE_TEST(cdlReadNMode10Form2, test_instances,
    // Bit 4 of Setmode asks for the 918h bytes of a Form 2 sector after its subheader, with or
    // without bit 5. 33:58:48 holds a Form 2 data sector that starts with its LBA and a 44h.
    static const uint8_t modes[] = {0x10, 0x30};
    uint8_t stat;
    unsigned size;
    uint8_t cause = mode10Read(0x20, 0x33, 0x58, 0x48, &stat, &size);
    ramsyscall_printf("Form 2 sector, mode 20: cause %i stat %02x size %x, subheader %02x\n", cause, stat, size, s_mode10Buffer[6]);
    cester_assert_uint_eq(1, cause);
    cester_assert_uint_eq(0x22, stat);
    cester_assert_uint_eq(0x924, size);
    cester_assert_uint_eq(0x28, s_mode10Buffer[6]);
    for (unsigned i = 0; i < 2; i++) {
        cause = mode10Read(modes[i], 0x33, 0x58, 0x48, &stat, &size);
        ramsyscall_printf("Form 2 sector, mode %02x: cause %i stat %02x size %x, data %02x %02x %02x %02x\n", modes[i], cause,
                          stat, size, s_mode10Buffer[0], s_mode10Buffer[1], s_mode10Buffer[2], s_mode10Buffer[3]);
        cester_assert_uint_eq(1, cause);
        cester_assert_uint_eq(0x22, stat);
        cester_assert_uint_eq(0x918, size);
        cester_assert_uint_eq(0xac, s_mode10Buffer[0]);
        cester_assert_uint_eq(0x54, s_mode10Buffer[1]);
        cester_assert_uint_eq(0x02, s_mode10Buffer[2]);
        cester_assert_uint_eq(0x44, s_mode10Buffer[3]);
    }
)

CESTER_MAYBE_TEST(cdlReadNMode10Form1, test_instances,
    // On a Form 1 sector the same bit only sets bit 3 of stat. The data ready still comes, but
    // the sector is not set up for transfer, so what can be read is left over from before.
    static const uint8_t modes[] = {0x10, 0x30};
    uint8_t stat;
    unsigned size;
    uint8_t cause = mode10Read(0x00, 0x22, 0x15, 0x25, &stat, &size);
    ramsyscall_printf("Form 1 sector, mode 00: cause %i stat %02x size %x\n", cause, stat, size);
    cester_assert_uint_eq(1, cause);
    cester_assert_uint_eq(0x22, stat);
    cester_assert_uint_eq(0x800, size);
    for (unsigned i = 0; i < 2; i++) {
        cause = mode10Read(modes[i], 0x22, 0x15, 0x25, &stat, &size);
        ramsyscall_printf("Form 1 sector, mode %02x: cause %i stat %02x size %x\n", modes[i], cause, stat, size);
        cester_assert_uint_eq(1, cause);
        cester_assert_uint_eq(0x2a, stat);
        cester_assert_uint_ne(0x918, size);
    }
)
