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

// The bus settings for the CD-ROM decide how long its DMA takes. Whole
// sectors, checked against their own EDC, say whether the data survives them.
// COM_DELAY also decides whether the SPU takes 32-bit writes: psyqo puts 132Ch
// back after each sector.

CESTER_BODY(
#define TIMING_SECTORS 32

struct SectorTiming { uint32_t dev5; uint32_t com; uint32_t chcr; uint32_t least; uint32_t most; };
static const struct SectorTiming s_sectorTimings[] = {
    {0x00020943, 0x0000132c, 0x11000000, 39000, 41000},  // The BIOS's own reads. 68 cycles per word.
    {0x00020943, 0x00001323, 0x11000000, 18000, 19500},  // PSYQo. 32 cycles per word.
    {0x00020843, 0x00031125, 0x11000000, 13500, 15000},  // What the BIOS sets at boot. 24 cycles per word.
    // Chopped: one word at a time, and 16 or 64 cycles for the CPU after it. The first one is what Sony's
    // CdGetSector2 does. Its bus setting takes 12 cycles per word in one go, but then every sector comes out
    // damaged on a SCPH-7001, and in chunks of eight words too.
    {0x21020843, 0x00001325, 0x11400100, 18800, 20500},
    {0x00020943, 0x00001323, 0x11400100, 29000, 31500},
    {0x21020843, 0x00001325, 0x11600100, 46500, 49000},
};
#define TIMINGS (sizeof(s_sectorTimings) / sizeof(s_sectorTimings[0]))
static uint32_t s_edcTable[256];
static uint32_t s_wholeSector[585];

struct TimedRead { int sectors; int bad; int empty; int address; uint32_t shortest; uint32_t longest; };

static struct TimedRead timedRead(const struct SectorTiming * timing, uint8_t mode) {
    struct TimedRead ret = { 0, 0, 0, 0, 0xffffffff, 0 };
    int previous = -1;
    uint8_t response[16];
    if (!resetCDRom() || !setMode(mode) || !seekLTo(0x30, 2, 0)) return ret;
    uint32_t dev5 = SBUS_DEV5_CTRL;
    uint32_t com = SBUS_COM_CTRL;
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_READN;
    waitCDRomIRQ();
    ackCDRomCause();
    readResponse(response);
    DPCR |= 0x8000;
    while (ret.sectors < TIMING_SECTORS) {
        waitCDRomIRQ();
        uint8_t cause = ackCDRomCause();
        readResponse(response);
        if (cause != 1) break;
        CDROM_REG0 = 0;
        CDROM_REG3 = 0;
        CDROM_REG3 = 0x80;
        while ((CDROM_REG0 & 0x40) == 0);
        SBUS_DEV5_CTRL = timing->dev5;
        SBUS_COM_CTRL = timing->com;
        for (int i = 0; i < 585; i++) s_wholeSector[i] = 0x5a5a5a5a;
        DMA_CTRL[DMA_CDROM].MADR = (uintptr_t)s_wholeSector;
        DMA_CTRL[DMA_CDROM].BCR = 585 | 0x10000;
        COUNTERS[2].mode = 0;
        COUNTERS[2].value = 0;
        DMA_CTRL[DMA_CDROM].CHCR = timing->chcr;
        while ((DMA_CTRL[DMA_CDROM].CHCR & 0x01000000) != 0);
        uint32_t cycles = COUNTERS[2].value & 0xffff;
        SBUS_DEV5_CTRL = dev5;
        SBUS_COM_CTRL = com;
        CDROM_REG3 = 0;
        if (cycles < ret.shortest) ret.shortest = cycles;
        if (cycles > ret.longest) ret.longest = cycles;
        // Header, subheader, data, EDC. Form 2 sectors hold more data.
        const uint8_t * bytes = (const uint8_t *)s_wholeSector;
        int end = (bytes[6] & 0x20) ? 2336 : 2060;
        uint32_t edc = 0;
        for (int i = 4; i < end; i++) edc = (edc >> 8) ^ s_edcTable[(edc ^ bytes[i]) & 0xff];
        uint32_t stored = 0;
        for (int i = 3; i >= 0; i--) stored = (stored << 8) | bytes[end + i];
        // Form 2 sectors may leave the EDC at 0.
        if ((bytes[6] & 0x20) && !stored) ret.empty++;
        else if (edc != stored) ret.bad++;
        // The header holds the address, one more every time, and the mode.
        int address = ((bytes[0] >> 4) * 10 + (bytes[0] & 15)) * 4500 + ((bytes[1] >> 4) * 10 + (bytes[1] & 15)) * 75 + (bytes[2] >> 4) * 10 + (bytes[2] & 15);
        if ((bytes[3] != 2) || ((previous >= 0) && (address != previous + 1))) ret.address++;
        previous = address;
        ret.sectors++;
    }
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_PAUSE;
    for (int i = 0; i < 4; i++) {
        waitCDRomIRQ();
        uint8_t cause = ackCDRomCause();
        readResponse(response);
        if (cause == 2) break;
    }
    return ret;
}
)

CESTER_TEST(dmaTimingsKeepTheData, test_instances,
    struct TimedRead reads[2][TIMINGS];
    for (unsigned i = 0; i < 256; i++) {
        uint32_t edc = i;
        for (int bit = 0; bit < 8; bit++) edc = (edc >> 1) ^ ((edc & 1) ? 0xd8018001 : 0);
        s_edcTable[i] = edc;
    }
    for (int fast = 0; fast < 2; fast++) {
        for (unsigned i = 0; i < TIMINGS; i++) {
            struct TimedRead * r = &reads[fast][i];
            *r = timedRead(&s_sectorTimings[i], fast ? 0xa0 : 0x20);
            ramsyscall_printf("DEV5=%08x COM=%08x CHCR=%08x speed %d: %d sectors, %d bad, %d without EDC, %d out of order, %d to %d cycles for 585 words\n", s_sectorTimings[i].dev5, s_sectorTimings[i].com, s_sectorTimings[i].chcr, fast + 1, r->sectors, r->bad, r->empty, r->address, r->shortest, r->longest);
        }
    }
    for (int fast = 0; fast < 2; fast++) {
        for (unsigned i = 0; i < TIMINGS; i++) {
            cester_assert_int_eq(TIMING_SECTORS, reads[fast][i].sectors);
            cester_assert_int_eq(0, reads[fast][i].bad);
            cester_assert_int_eq(0, reads[fast][i].address);
            cester_assert_int_lt(reads[fast][i].empty, 24);
            cester_assert_int_eq(reads[fast][0].empty, reads[fast][i].empty);
            // SCPH-7001: 39940, 18740, 14280, 19530, 29930 and 47600 cycles.
            cester_assert_uint_ge(reads[fast][i].shortest, s_sectorTimings[i].least);
            cester_assert_uint_lt(reads[fast][i].longest, s_sectorTimings[i].most);
        }
    }
)
