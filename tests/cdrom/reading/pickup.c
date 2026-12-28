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


// A program that takes a sector in parts keeps getting that sector when the
// next one is announced in between, before and after the acknowledge, and also
// when it sets the data request again. The next sector comes once the request
// went to 0 and back. A sector that is acknowledged late is still the one the
// port gives, even 14ms after it came, and the data ready after it comes 392us
// after the acknowledge or later. All measured on a SCPH-7001. Elmo in
// Grouchland (USA) takes each sector with two DMAs.
CESTER_BODY(
static void pickupRequest(int renew) {
    CDROM_REG0 = 0;
    if (renew) CDROM_REG3_UC = 0;
    CDROM_REG3_UC = 0x80;
    uint16_t from = COUNTERS[2].value;
    while (!(CDROM_REG0_UC & 0x40) && (gapUs(from, COUNTERS[2].value) < 250));
}

// How many sectors after 00:12:00 a sector is, by its header.
static int pickupPlace(const uint8_t * header) {
    if ((header[0] != 0x00) || (header[1] != 0x12) || (header[2] > 0x09)) return -1;
    return header[2];
}

// Reads from 00:12:00 at double speed, all 2340 bytes of a sector, and waits
// for the first data ready, without acknowledging it.
static int pickupStart() {
    static const uint8_t mode = 0xa0;
    uint8_t response[16];
    uint16_t at;
    CDROM_REG0 = 0;
    CDROM_REG3_UC = 0;
    CDROM_REG2 = mode;
    CDROM_REG1 = CDL_SETMODE;
    waitCDRomIRQ();
    ackCDRomCause();
    readResponse(response);
    if (!setLoc(0, 0x12, 0)) return 0;
    COUNTERS[2].mode = 0x0200;
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_READN;
    if (gapPoll(&at) != 3) return 0;
    gapAck();
    readResponse(response);
    return gapPoll(&at) == 1;
}

static void pickupStop() {
    uint8_t response[16];
    CDROM_REG0 = 0;
    CDROM_REG3_UC = 0;
    CDROM_REG1 = CDL_PAUSE;
    for (int i = 0; i < 8; i++) {
        waitCDRomIRQ();
        uint8_t cause = ackCDRomCause();
        readResponse(response);
        if (cause == 2) break;
    }
}

struct Pickup {
    int ready;
    int wrong;
    int left;
    int first;
    int next;
};

static uint8_t s_pickupWhole[2340];

// Takes the first sector in one go, to compare the others with it.
static int pickupLearn() {
    uint8_t response[16];
    int ok = pickupStart();
    if (ok) {
        gapAck();
        readResponse(response);
        pickupRequest(1);
        for (int i = 0; i < 2340; i++) s_pickupWhole[i] = CDROM_REG2_UC;
        ok = pickupPlace(s_pickupWhole) == 0;
    }
    pickupStop();
    return ok;
}

// Takes `count` bytes of the first sector, and the others after the second one
// was announced: half of them before its acknowledge, half after.
static struct Pickup pickupInParts(int count) {
    struct Pickup ret = {0, 0, 0, -1, -1};
    static uint8_t bytes[2400];
    uint8_t response[16];
    uint16_t at;
    if (pickupStart()) {
        gapAck();
        readResponse(response);
        pickupRequest(1);
        for (int i = 0; i < count; i++) bytes[i] = CDROM_REG2_UC;
        ret.ready = gapPoll(&at) == 1;
        int half = count + (2340 - count) / 2;
        CDROM_REG0 = 0;
        int i = count;
        while ((i < half) && (CDROM_REG0_UC & 0x40)) bytes[i++] = CDROM_REG2_UC;
        pickupRequest(0);
        gapAck();
        readResponse(response);
        CDROM_REG0 = 0;
        while ((i < 2400) && (CDROM_REG0_UC & 0x40)) bytes[i++] = CDROM_REG2_UC;
        ret.left = i - count;
        ret.first = pickupPlace(bytes);
        pickupRequest(1);
        uint8_t header[4];
        for (i = 0; i < 4; i++) header[i] = CDROM_REG2_UC;
        ret.next = pickupPlace(header);
        for (i = 0; i < 2340; i++) ret.wrong += bytes[i] != s_pickupWhole[i];
    }
    pickupStop();
    return ret;
}

// Acknowledges the first sector only `us` after it came, then takes the start
// of it, and the start of the one after the next data ready.
static struct Pickup pickupLate(uint32_t us, uint32_t * gap) {
    struct Pickup ret = {0, 0, 0, -1, -1};
    uint8_t header[4];
    uint8_t response[16];
    uint16_t at;
    if (pickupStart()) {
        gapWait(us);
        gapAck();
        uint16_t acked = COUNTERS[2].value;
        readResponse(response);
        pickupRequest(1);
        for (int i = 0; i < 4; i++) header[i] = CDROM_REG2_UC;
        ret.first = pickupPlace(header);
        ret.ready = gapPoll(&at) == 1;
        *gap = gapUs(acked, at);
        gapAck();
        readResponse(response);
        pickupRequest(1);
        for (int i = 0; i < 4; i++) header[i] = CDROM_REG2_UC;
        ret.next = pickupPlace(header);
    }
    pickupStop();
    return ret;
}
)

CESTER_TEST(pickupAcrossTheNextSector, test_instances,
    static const uint16_t counts[] = {0, 12, 1024};
    cester_assert_int_ne(0, resetCDRom());
    cester_assert_int_eq(1, pickupLearn());
    for (unsigned i = 0; i < sizeof(counts) / sizeof(counts[0]); i++) {
        struct Pickup p = pickupInParts(counts[i]);
        ramsyscall_printf("Pickup in parts, %d first: %d more, from sector %d, %d wrong, then sector %d\n", counts[i], p.left, p.first, p.wrong, p.next);
        cester_assert_int_eq(1, p.ready);
        cester_assert_int_eq(2340 - counts[i], p.left);
        cester_assert_int_eq(0, p.first);
        cester_assert_int_eq(0, p.wrong);
        cester_assert_int_eq(1, p.next);
    }
)

CESTER_TEST(pickupAfterALateAcknowledge, test_instances,
    static const uint16_t delays[] = {6200, 6400, 6500, 6600, 6700, 6800, 7000, 8000, 14000};
    uint32_t shortest = 0xffffffff;
    cester_assert_int_ne(0, resetCDRom());
    for (unsigned i = 0; i < 2 * sizeof(delays) / sizeof(delays[0]); i++) {
        uint32_t us = delays[i / 2];
        uint32_t gap = 0;
        struct Pickup p = pickupLate(us, &gap);
        ramsyscall_printf("Acknowledge after %dus: sector %d, next data ready %dus later with sector %d\n", us, p.first, gap, p.next);
        cester_assert_int_eq(1, p.ready);
        cester_assert_int_eq(0, p.first);
        cester_assert_int_eq(us == 14000 ? 2 : 1, p.next);
        if (gap < shortest) shortest = gap;
    }
    // 392us is the shortest of 94 on one console, so a bit less passes too.
    cester_assert_uint_ge(shortest, 350);
)
