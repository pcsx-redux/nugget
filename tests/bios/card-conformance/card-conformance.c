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

// What the kernel's controller driver, memory card driver and "bu" device do,
// call by call, as the SCPH-5501's kernel answers. The same program runs on a
// console, on a retail image and on OpenBIOS. Every case prints what it saw in
// an OBS line before it checks it.
//
// The cases named without_a_card need a slot that is really empty, and take
// whichever slot is. The controller cases take whatever is plugged in. The
// cases named card_ need a test card in SLOT (0 = slot 1, 1 = slot 2).
//
// THIS TEST ERASES THE CARD in SLOT, and leaves it formatted and empty. It
// refuses a PocketStation, a card with a replaced sector, and a card with any
// save on it that is not called BIMEMTEST. With WRITES at 0 nothing here writes to
// any card, whatever is in the slots. Some third party cards hold only 64 KB,
// so nothing goes behind block 7.

#include <stdint.h>

#include "common/hardware/hwregs.h"
#include "common/kernel/openbios.h"
#include "common/psxlibc/stdio.h"
#include "tests/bios/memcard-files/card-util.h"

#ifndef SLOT
#define SLOT 0
#endif
#ifndef WRITES
#define WRITES 1
#endif

#define PORT (SLOT << 4)

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

#define OBS(row, format, ...) LOG("OBS " row " " format "\n", __VA_ARGS__)
// The assertions of cester evaluate what they are given more than once.
#define CHECK(expected, value)                 \
    do {                                       \
        uint32_t seen = (uint32_t)(value);     \
        cester_assert_uint_eq(expected, seen); \
    } while (0)

// clang-format off

CESTER_BODY(
    static int s_kind[2];
    // The port of a slot with nothing in it, or -1.
    static int s_empty = -1;
    // Both slots are empty, or hold only the card this test may write to.
    static int s_bothSafe = 0;
    static int s_ready = 0;
    static uint8_t s_frame[128] __attribute__((aligned(4)));
    static uint8_t s_big[0x2000] __attribute__((aligned(4)));
    static struct DirEntry s_entry;

    // Scanlines, counted by timer 1. 65536 of them are about four seconds.
    static uint32_t lines(void) { return COUNTERS[1].value & 0xffff; }
    static uint32_t since(uint32_t start) { return (lines() - start) & 0xffff; }
    static void waitLines(uint32_t count) {
        uint32_t start = lines();
        for (uint32_t spin = 0; spin < 0x800000 && since(start) < count; spin++) __asm__ volatile("" : : : "memory");
    }
    static void waitVblanks(uint32_t count) { waitLines(count * 314 + 20); }
    // Vblanks, from scanlines, rounded.
    static int frames(uint32_t count) { return (count * 10 / 263 + 5) / 10; }

    // The events that came, as bits: 1 for spec 4, 2 for 8000h, 4 for 100h, 8
    // for 2000h, 10h for 200h and 20h for 8001h. The ones of the single sector
    // calls are bits 0 to 7, the ones of the bu device bits 8 to 15.
    static uint32_t s_other[2];
    static const uint32_t s_allSpecs[6] = {0x0004, 0x8000, 0x0100, 0x2000, 0x0200, 0x8001};
    static uint32_t poll(void) {
        uint32_t came = 0;
        for (int i = 0; i < EVENTS; i++) {
            if (syscall_testEvent(s_hw[i])) came |= 1 << i;
            if (syscall_testEvent(s_bu[i])) came |= 0x100 << i;
        }
        for (int i = 0; i < 2; i++) if (syscall_testEvent(s_other[i])) came |= 0x10 << i;
        return came;
    }

    // Until the slot is idle again, and a little longer.
    static uint32_t settle(int port) {
        uint32_t came = 0;
        uint32_t start = lines();
        while (since(start) < 6000) {
            came |= poll();
            if (CU(cardStatus)(port >> 4) & 1) break;
        }
        start = lines();
        while (since(start) < 60) came |= poll();
        return came;
    }

    // Until the bu device reports something, and a little longer.
    static uint32_t settleBu(uint32_t limit) {
        uint32_t came = 0;
        uint32_t start = lines();
        while (since(start) < limit && !(came & 0xff00)) came |= poll();
        start = lines();
        while (since(start) < 60) came |= poll();
        return came;
    }

    static char s_paths[4][48];
    static int s_nextPath = 0;
    static const char *path(int port, const char *name) {
        char *p = s_paths[s_nextPath++ & 3];
        p[0] = 'b';
        p[1] = 'u';
        p[2] = '0' + (port >> 4);
        p[3] = '0';
        p[4] = ':';
        int i = 0;
        for (; name[i] && i < 40; i++) p[5 + i] = name[i];
        p[5 + i] = 0;
        return p;
    }

    static int s_errno;
    static int tryOpen(int port, const char *name, int mode) {
        int fd = syscall_open(path(port, name), mode);
        s_errno = CU(getErrno)();
        if (fd >= 0) syscall_close(fd);
        return fd;
    }

    static void clear(uint8_t *buf, uint32_t len, uint8_t value) {
        for (uint32_t i = 0; i < len; i++) buf[i] = value;
    }

    static int isAll(const uint8_t *buf, uint32_t len, uint8_t value) {
        for (uint32_t i = 0; i < len; i++) if (buf[i] != value) return 0;
        return 1;
    }

    static void fill(uint8_t *buf, uint32_t len, uint32_t seed) {
        uint32_t x = seed * 2654435761u + 7;
        for (uint32_t i = 0; i < len; i++) {
            x = x * 1103515245u + 12345u;
            buf[i] = (uint8_t)(x >> 16);
        }
    }

    static int same(const uint8_t *a, const uint8_t *b, uint32_t len) {
        for (uint32_t i = 0; i < len; i++) if (a[i] != b[i]) return 0;
        return 1;
    }

    static int holds(const uint8_t *buf, uint32_t seed) {
        uint8_t expected[128];
        fill(expected, 128, seed);
        return same(buf, expected, 128);
    }

    static int isEntry(const char *name) {
        int i = 0;
        for (; name[i]; i++) if (s_entry.name[i] != name[i]) return 0;
        return i == 20 || s_entry.name[i] == 0;
    }

    static void hex(const uint8_t *p, int count) {
        for (int i = 0; i < count; i++) LOG("%02x", p[i]);
        LOG("\n");
    }
)

CESTER_TEST(prepare, ti,
    COUNTERS[1].mode = 0x100;
    for (int slot = 0; slot < 2; slot++) {
        s_kind[slot] = whatIsInSlot(slot);
        LOG("OBS P slot %d: %s\n", slot + 1, s_kind[slot] == SLOT_EMPTY ? "empty" : s_kind[slot] == SLOT_CARD ? "a card" : "a PocketStation");
    }
    openCardEvents();
    for (int i = 0; i < 2; i++) {
        s_other[i] = syscall_openEvent(0xf0000011, s_allSpecs[4 + i], 0x2000, 0);
        syscall_enableEvent(s_other[i]);
    }
    OBS("P", "the last event %08x", s_other[1]);
    CHECK(1, (s_other[1] >> 16) == 0xf100);
    int first = CU(initCard)(0);
    int started = CU(startCard)();
    int status0 = CU(cardStatus)(0);
    int status1 = CU(cardStatus)(1);
    int automatic = CU(cardAuto)(0);
    int second = CU(initCard)(0);
    CU(startCard)();
    OBS("A1", "InitCARD2 %x, StartCARD2 %x, status %02x %02x, _card_auto %x", first, started, status0, status1, automatic);
    CHECK(1, started);
    CHECK(1, status0);
    CHECK(1, status1);
    OBS("A21", "a second InitCARD2 %x", second);
    CHECK(1, second);
    int clear0 = CU(clearPad)(0);
    int clear1 = CU(clearPad)(1);
    int clear2 = CU(clearPad)(1);
    OBS("A22", "ChangeClearPAD(0) %x, (1) %x, (1) %x", clear0, clear1, clear2);
    CHECK(1, clear0);
    CHECK(0, clear1);
    CHECK(1, clear2);
    // A slot also has to time out three times on a read to count as empty.
    for (int slot = 0; slot < 2; slot++) for (int i = 0; i < 3 && s_kind[slot] == SLOT_EMPTY; i++) {
        syscall_mcReadSector(slot << 4, 0, s_big);
        settle(slot << 4);
        if (CU(cardStatus)(slot) != 0x11) s_kind[slot] = SLOT_POCKETSTATION;
    }
    if (s_kind[SLOT] == SLOT_EMPTY) s_empty = PORT;
    else if (s_kind[1 - SLOT] == SLOT_EMPTY) s_empty = PORT ^ 0x10;
    s_bothSafe = s_kind[0] == SLOT_EMPTY && s_kind[1] == SLOT_EMPTY;
)

#if WRITES
CESTER_BODY(
    static uint8_t s_dir[36][128];

    // A frame of the directory a formatted card has.
    static void emptyFrame(int s) {
        clear(s_frame, 128, 0);
        if (s == 0) {
            s_frame[0] = 'M';
            s_frame[1] = 'C';
        } else if (s < 16) {
            s_frame[0] = 0xa0;
            s_frame[8] = s_frame[9] = 0xff;
        } else {
            clear(s_frame, 4, 0xff);
            s_frame[8] = s_frame[9] = 0xff;
        }
        uint8_t x = 0;
        for (int i = 0; i < 127; i++) x ^= s_frame[i];
        s_frame[127] = x;
    }

    static int isEmptyFrame(int s, const uint8_t *frame) {
        emptyFrame(s);
        return same(s_frame, frame, 128);
    }

    static int isOurs(const uint8_t *d) { return same(d + 10, (const uint8_t *)"BIMEMTEST", 9); }

    // Reads only. Frame 0 alone could be the one lost sector of a card full of
    // saves, so without it the rest of the directory has to be blank as well.
    static int mayErase(void) {
        for (int s = 0; s < 36; s++) {
            if (sectorRead(PORT, s, s_dir[s]) == DONE) continue;
            LOG("  sector %d is not readable\n", s);
            return 0;
        }
        if (s_dir[0][0] != 'M' || s_dir[0][1] != 'C') {
            for (int s = 0; s < 36; s++) {
                if (isAll(s_dir[s], 128, 0) || isAll(s_dir[s], 128, 0xff)) continue;
                if (s == 0 || !isEmptyFrame(s, s_dir[s])) return 0;
            }
            return 1;
        }
        for (int s = 1; s < 16; s++) {
            uint8_t *d = s_dir[s];
            uint8_t x = 0;
            for (int i = 0; i < 128; i++) x ^= d[i];
            if (x != 0) return 0;
            if ((d[0] & 0xf0) == 0xa0) continue;
            // The later blocks of a save have no name of their own.
            if (d[0] == 0x52 || d[0] == 0x53) continue;
            if (d[0] != 0x51 || !isOurs(d)) return 0;
        }
        for (int s = 16; s < 36; s++) if (!isAll(s_dir[s], 4, 0xff)) return 0;
        return 1;
    }

    static int s_testCard = 0;

    static int put(int sector, uint32_t seed) {
        fill(s_frame, 128, seed);
        return sectorWrite(PORT, sector, s_frame) == DONE;
    }

    static int sectorHolds(int sector, uint32_t seed) {
        return sectorRead(PORT, sector, s_frame) == DONE && holds(s_frame, seed);
    }

    static int format(void) { return CU(format)(path(PORT, "")); }

    static int create(const char *name, int blocks) { return tryOpen(PORT, name, PSXF_CREAT | (blocks << 16)); }

    static struct DirEntry *first(const char *pattern) {
        clear((uint8_t *)&s_entry, sizeof(s_entry), 0xaa);
        return CU(firstFile)(path(PORT, pattern), &s_entry);
    }

    // One entry of the directory on the card, into s_frame, with a line.
    static int s_entryIsGood;
    static void readEntry(int block) {
        int e = sectorRead(PORT, block, s_frame);
        uint8_t x = 0;
        for (int i = 0; i < 128; i++) x ^= s_frame[i];
        s_entryIsGood = e == DONE && x == 0;
        LOG("OBS   entry %d, good %d: ", block, s_entryIsGood);
        hex(s_frame, 40);
    }
    static int entryIs(int block, uint32_t state, uint32_t size, uint32_t next, const char *name) {
        readEntry(block);
        const uint32_t *words = (const uint32_t *)s_frame;
        if (!s_entryIsGood || words[0] != state || words[1] != size || (words[2] & 0xffff) != next) return 0;
        for (int i = 0; ; i++) {
            if (s_frame[10 + i] != name[i]) return 0;
            if (name[i] == 0) return 1;
        }
    }

    // Everything the kernel lists for a pattern.
    static int list(const char *pattern) {
        int count = 0;
        struct DirEntry *e = first(pattern);
        LOG("OBS   list %s:", pattern);
        for (; e && count < 16; count++) {
            LOG(" %s(%x,%x)", s_entry.name, s_entry.attributes, s_entry.size);
            e = CU(nextFile)(&s_entry);
        }
        LOG(" error %x\n", CU(getErrno)());
        return count;
    }
)

CESTER_TEST(card_is_one_to_erase, ti,
    // A card that has not been written to since it got power is a new one.
    if (s_kind[SLOT] == SLOT_CARD) {
        uint32_t came[3];
        for (int i = 0; i < 3; i++) {
            int r = CU(cardInfo)(PORT);
            came[i] = settle(PORT);
            CHECK(1, came[i] == 0x0808 || came[i] == 0x0101);
            CHECK(came[0], came[i]);
            OBS("C1", "_card_info %x, events %04x, status %02x", r, came[i], CU(cardStatus)(SLOT));
            CHECK(1, CU(cardStatus)(SLOT));
        }
        int erasable = mayErase();
        LOG("OBS P the card is %s\n", erasable ? "one to erase" : "REFUSED");
        cester_assert_int_eq(1, erasable);
        s_testCard = s_ready = erasable;
        if (s_bothSafe == 0 && s_kind[1 - SLOT] == SLOT_EMPTY && erasable) s_bothSafe = 1;
    }
    cester_assert_int_eq(SLOT_CARD, s_kind[SLOT]);
)

CESTER_TEST(card_new_state, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        syscall_mcAllowNewCard();
        CU(cardInfo)(PORT);
        uint32_t allowed = settle(PORT);
        CU(cardInfo)(PORT);
        uint32_t after = settle(PORT);
        CHECK(0x0101, allowed);
        OBS("C2", "_card_info after _new_card %04x, the next one %04x", allowed, after);
        fill(s_frame, 128, 1);
        // Not even a write gets through to a new card, unless it is allowed to.
        syscall_mcWriteSector(PORT, 0x3f, s_frame);
        uint32_t write1 = settle(PORT);
        CU(cardInfo)(PORT);
        uint32_t info1 = settle(PORT);
        syscall_mcAllowNewCard();
        syscall_mcWriteSector(PORT, 0x3f, s_frame);
        uint32_t write2 = settle(PORT);
        CU(cardInfo)(PORT);
        uint32_t info2 = settle(PORT);
        OBS("C3", "write %04x, info %04x, write %04x, info %04x, status %02x", write1, info1, write2, info2, CU(cardStatus)(SLOT));
        // The two bytes sent before the kernel gives up clear the new state of a real
        // card (tests/sio/card-write), but not of the emulator's.
        CHECK(1, info1 == after || info1 == 0x0101);
        CHECK(1, after == 0x0808 ? write1 == 0x0008 : write1 == 0x0001);
        CHECK(0x0001, write2);
        CHECK(0x0101, info2);
        CHECK(1, CU(cardStatus)(SLOT));
    }
)
#endif

// The slot in s_empty has no card, so every one of these ends on a timeout. A
// console can have something in both slots, so only the slot 1 build asks for one.
#if SLOT == 0
#define CHECK_EMPTY_SLOT() cester_assert_int_ge(s_empty, 0)
#else
#define CHECK_EMPTY_SLOT() \
    if (s_empty < 0) ramsyscall_printf("Not run, no slot is empty: %s\n", __func__)
#endif

CESTER_TEST(info_without_a_card, ti,
    CHECK_EMPTY_SLOT();
    if (s_empty >= 0) {
        int slot = s_empty >> 4;
        poll();
        enterCriticalSection();
        int r = CU(cardInfo)(s_empty);
        int busy = CU(cardStatus)(slot);
        leaveCriticalSection();
        uint32_t came = settle(s_empty);
        int status = CU(cardStatus)(slot);
        int waited = CU(cardWait)(slot);
        OBS("A2", "_card_info %x, status %02x", r, busy);
        CHECK(1, r);
        CHECK(8, busy);
        OBS("A4", "events %04x", came);
        CHECK(0x0404, came);
        OBS("A5", "status %02x, _card_wait %02x", status, waited);
        CHECK(0x11, status);
        CHECK(0x11, waited);
        enterCriticalSection();
        CU(cardInfo)(s_empty);
        int info = CU(cardInfo)(s_empty);
        int read = syscall_mcReadSector(s_empty, 0, s_big);
        int write = syscall_mcWriteSector(s_empty, 0, s_big);
        busy = CU(cardStatus)(slot);
        leaveCriticalSection();
        came = settle(s_empty);
        OBS("A3", "while busy: _card_info %x, _card_read %x, _card_write %x, status %02x, then events %04x", info, read, write, busy, came);
        CHECK(0, info);
        CHECK(0, read);
        CHECK(0, write);
        CHECK(8, busy);
        CHECK(0x0004, came);
        int chan = CU(cardChan)();
        OBS("A6", "port %02x, _card_chan %02x", s_empty, chan);
        CHECK(s_empty, chan);
        enterCriticalSection();
        int sub = CU(cardInfoSub)(s_empty);
        busy = CU(cardStatus)(slot);
        leaveCriticalSection();
        came = settle(s_empty);
        OBS("A9", "_card_info_subfunc %x, status %02x, events %04x", sub, busy, came);
        CHECK(1, sub);
        CHECK(8, busy);
        CHECK(0x0004, came);
        r = CU(cardLoad)(s_empty);
        busy = CU(cardStatus)(slot);
        came = settleBu(6000);
        OBS("A10", "_card_load %x, status %02x, events %04x", r, busy, came);
        CHECK(1, r);
        CHECK(2, busy);
        CHECK(0x0404, came);
    }
)

CESTER_TEST(sectors_without_a_card, ti,
    CHECK_EMPTY_SLOT();
    if (s_empty >= 0) {
        int slot = s_empty >> 4;
        clear(s_big, 128, 0xaa);
        int r = syscall_mcReadSector(s_empty, 0, s_big);
        uint32_t came = settle(s_empty);
        int status = CU(cardStatus)(slot);
        OBS("A7", "_card_read %x, events %04x, status %02x, buffer untouched %d", r, came, status, isAll(s_big, 128, 0xaa));
        CHECK(1, r);
        CHECK(0x0004, came);
        CHECK(0x11, status);
        CHECK(1, isAll(s_big, 128, 0xaa));
        int r1 = syscall_mcReadSector(s_empty, 0x401, s_big);
        int r2 = syscall_mcReadSector(s_empty, -1, s_big);
        int w1 = syscall_mcWriteSector(s_empty, 0x401, s_big);
        int w2 = syscall_mcWriteSector(s_empty, -1, s_big);
        OBS("A8", "sector 401h and -1: read %x %x, write %x %x, status %02x", r1, r2, w1, w2, CU(cardStatus)(slot));
        CHECK(0, r1);
        CHECK(0, r2);
        CHECK(0, w1);
        CHECK(0, w2);
        CHECK(0x11, CU(cardStatus)(slot));
    }
)

CESTER_TEST(files_without_a_card, ti,
    CHECK_EMPTY_SLOT();
    if (s_empty >= 0) {
        int fd = tryOpen(s_empty, "BIMEMTEST-X", PSXF_READ);
        OBS("A11", "open %d, error %x", fd, s_errno);
        CHECK(-1, fd);
        CHECK(0x10, s_errno);
        int erased = CU(erase)(path(s_empty, "BIMEMTEST-X"));
        int error1 = CU(getErrno)();
        int renamed = CU(rename)(path(s_empty, "BIMEMTEST-X"), path(s_empty, "BIMEMTEST-Y"));
        int error2 = CU(getErrno)();
        OBS("A12", "erase %x, error %x, rename %x, error %x", erased, error1, renamed, error2);
        CHECK(0, erased);
        CHECK(0x10, error1);
        CHECK(0, renamed);
        CHECK(0x10, error2);
        syscall_close(99);
        int closeError = CU(getErrno)();
        struct DirEntry *e = CU(firstFile)(path(s_empty, "*"), &s_entry);
        int error3 = CU(getErrno)();
        OBS("A13", "close(99) error %x, firstfile %x, error %x", closeError, e, error3);
        CHECK(9, closeError);
        CHECK(0, e);
        CHECK(9, error3);
        int auto1 = CU(cardAuto)(1);
        int auto2 = CU(cardAuto)(1);
        int auto3 = CU(cardAuto)(0);
        OBS("A15", "_card_auto(1) %x, (1) %x, (0) %x", auto1, auto2, auto3);
        CHECK(0, auto1);
        CHECK(1, auto2);
        CHECK(1, auto3);
        syscall_setDeviceStatus(1);
        fd = tryOpen(s_empty, "BIMEMTEST-X", PSXF_READ);
        int mode = syscall_getDeviceStatus();
        syscall_setDeviceStatus(0);
        OBS("A17", "find mode after an open that found no card %x", mode);
        CHECK(-1, fd);
        CHECK(1, mode);
        clear(s_big, 128, 0xaa);
        fd = syscall_open(path(s_empty, "BIMEMTEST-X"), PSXF_CREAT | PSXF_ASYNC | (1 << 16));
        int error4 = CU(getErrno)();
        if (fd >= 0) syscall_close(fd);
        OBS("A26", "asynchronous create %d, error %x", fd, error4);
        CHECK(-1, fd);
        CHECK(0x1c, error4);
    }
)

// _bu_init writes to sector 3Fh of any card in either slot.
CESTER_TEST(bu_init_without_a_card, ti,
    CHECK_EMPTY_SLOT();
    if (s_empty >= 0 && s_bothSafe) {
        CU(cardAuto)(1);
        int r = CU(buInit)();
        int automatic = CU(cardAuto)(0);
        OBS("A16", "_bu_init %x, then _card_auto(0) %x", r, automatic);
        CHECK(0, r);
        CHECK(0, automatic);
        uint32_t start = lines();
        int fd = syscall_open(path(s_empty, "BIMEMTEST-X"), PSXF_READ | PSXF_ASYNC);
        uint32_t took = since(start);
        int error = CU(getErrno)();
        if (fd >= 0) syscall_close(fd);
        OBS("A14", "asynchronous open %d, error %x, %d lines", fd, error, took);
        CHECK(-1, fd);
        CHECK(2, error);
        cester_assert_uint_lt(took, 200);
    }
)

CESTER_TEST(vblank_takes_events_back, ti,
    static const uint32_t classes[2] = {0xf0000011, 0xf4000001};
    uint32_t left[3];
    for (int arm = 0; arm < 3; arm++) {
        if (arm == 1) CU(stopCard)();
        if (arm == 2) CU(startCard)();
        poll();
        for (int i = 0; i < 6; i++) syscall_deliverEvent(classes[arm == 2], s_allSpecs[i]);
        waitVblanks(2);
        left[arm] = poll();
    }
    OBS("A18", "F0000011h events left after two Vblanks %04x", left[0]);
    OBS("A19", "the same after StopCARD2 %04x", left[1]);
    OBS("A20", "F4000001h with the driver running %04x", left[2]);
    CHECK(0x0020, left[0]);
    CHECK(0x003f, left[1]);
    CHECK(0x0f00, left[2]);
)

CESTER_BODY(
    static uint8_t s_pad[2][0x28];

    static void padsOn(int size0, int size1) {
        CU(stopCard)();
        clear(s_pad[0], 0x28, 0xaa);
        clear(s_pad[1], 0x28, 0xaa);
        syscall_initPad(s_pad[0], size0, s_pad[1], size1);
    }

    static void padsOff(void) {
        syscall_stopPad();
        CU(initCard)(0);
        CU(startCard)();
    }

    // The longest time, in CPU cycles, that the main program stands still
    // over some frames: the driver's work in the Vblank interrupt.
    static uint32_t longestGap(void) {
        COUNTERS[2].mode = 0;
        uint32_t longest = 0;
        uint32_t start = lines();
        uint32_t last = COUNTERS[2].value & 0xffff;
        while (since(start) < 1600) {
            uint32_t now = COUNTERS[2].value & 0xffff;
            uint32_t gap = (now - last) & 0xffff;
            if (gap > longest) longest = gap;
            last = now;
        }
        return longest;
    }
)

CESTER_TEST(pad_buffers, ti,
    CU(stopCard)();
    enterCriticalSection();
    padsOn(0x22, 0x22);
    int zeros = isAll(s_pad[0], 0x22, 0) && isAll(s_pad[1], 0x22, 0);
    int behind = isAll(s_pad[0] + 0x22, 6, 0xaa) && isAll(s_pad[1] + 0x22, 6, 0xaa);
    padsOn(4, 0x22);
    int zeros4 = isAll(s_pad[0], 4, 0);
    int behind4 = isAll(s_pad[0] + 4, 0x24, 0xaa);
    leaveCriticalSection();
    OBS("B1", "22h bytes cleared %d, the ones behind kept %d", zeros, behind);
    OBS("B2", "4 bytes cleared %d, the ones behind kept %d", zeros4, behind4);
    CHECK(1, zeros);
    CHECK(1, behind);
    CHECK(1, zeros4);
    CHECK(1, behind4);
    syscall_startPad();
    waitVblanks(3);
    LOG("OBS B5 port 1 with a size of 4: ");
    hex(s_pad[0], 0x28);
    int id4 = s_pad[0][1];
    int status4 = s_pad[0][0];
    int written = isAll(s_pad[0] + 4, 4, 0xaa) == 0;
    syscall_stopPad();
    // The size is not looked at: a pad with more than two bytes writes them.
    CHECK(status4 == 0 && (id4 & 0x0f) != 1, written);
    padsOn(0x22, 0x22);
    syscall_startPad();
    waitVblanks(3);
    for (int port = 0; port < 2; port++) {
        LOG("OBS B3/B4 port %d: ", port + 1);
        hex(s_pad[port], 0x28);
        uint8_t status = s_pad[port][0];
        int bytes = status == 0 ? (((s_pad[port][1] - 1) & 0x0f) + 1) * 2 + 2 : 2;
        CHECK(1, status == 0 || status == 0xff);
        if (status) CHECK(0, s_pad[port][1]);
        CHECK(1, isAll(s_pad[port] + bytes, 0x22 - bytes, 0));
        CHECK(1, isAll(s_pad[port] + 0x22, 6, 0xaa));
    }
    uint32_t gap = longestGap();
    syscall_stopPad();
    s_pad[0][0] = 0x5a;
    s_pad[1][0] = 0x5a;
    waitVblanks(3);
    int stopped = s_pad[0][0] == 0x5a && s_pad[1][0] == 0x5a;
    OBS("B6", "status bytes kept after StopPAD2 %d", stopped);
    CHECK(1, stopped);
    uint32_t none = longestGap();
    syscall_startPad();
    waitVblanks(2);
    CU(initCard)(0);
    CU(startCard)();
    s_pad[0][0] = 0x5a;
    s_pad[1][0] = 0x5a;
    waitVblanks(3);
    int without = s_pad[0][0] == 0x5a && s_pad[1][0] == 0x5a;
    uint32_t cards = longestGap();
    CU(initCard)(1);
    CU(startCard)();
    s_pad[0][0] = 0x5a;
    s_pad[1][0] = 0x5a;
    waitVblanks(3);
    int with = s_pad[0][0] != 0x5a && s_pad[1][0] != 0x5a;
    OBS("B7", "InitCARD2(0) stops the pads %d", without);
    OBS("B8", "InitCARD2(1) keeps them going %d", with);
    CHECK(1, without);
    CHECK(1, with);
    OBS("B14", "Vblank cycles: pads %d, cards alone %d, neither %d", gap, cards, none);
    padsOff();
)

CESTER_TEST(stop_pad_stops_cards, ti,
    CHECK_EMPTY_SLOT();
    if (s_empty >= 0) {
        int slot = s_empty >> 4;
        padsOn(0x22, 0x22);
        syscall_startPad();
        CU(startCard)();
        syscall_stopPad();
        CU(cardInfo)(s_empty);
        waitVblanks(10);
        int stuck = CU(cardStatus)(slot);
        poll();
        CU(startCard)();
        uint32_t came = settle(s_empty);
        int after = CU(cardStatus)(slot);
        OBS("B9", "status 10 Vblanks after StopPAD2 %02x, StartCARD2 again: events %04x, status %02x", stuck, came, after);
        CHECK(8, stuck);
        CHECK(0x0404, came);
        CHECK(0x11, after);
        padsOff();
    }
)

CESTER_TEST(pad_init2, ti,
    static uint32_t buttons;
    volatile uint32_t *zero = (volatile uint32_t *)0x80000000;
    CU(stopCard)();
    buttons = 0x12345678;
    int r = CU(padInit2)(0x20000000, &buttons, 0, 0);
    waitVblanks(3);
    uint32_t stored = buttons;
    uint32_t called = CU(padDr)();
    OBS("B10", "PAD_init2 %x, buttons %08x, PAD_dr %08x", r, stored, called);
    CHECK(2, r);
    CHECK(0xffffffff, stored);
    CHECK(0xffffffff, called);
    syscall_stopPad();
    enterCriticalSection();
    uint32_t saved = *zero;
    CU(padInit2)(0x20000000, 0, 0, 0);
    enterCriticalSection();
    *zero = 0x12345678;
    leaveCriticalSection();
    waitVblanks(3);
    enterCriticalSection();
    uint32_t automatic = *zero;
    *zero = 0x12345678;
    called = CU(padDr)();
    uint32_t manual = *zero;
    *zero = saved;
    leaveCriticalSection();
    OBS("B12", "address 0 after three Vblanks %08x, PAD_dr %08x, address 0 %08x", automatic, called, manual);
    CHECK(0x12345678, automatic);
    CHECK(0xffffffff, called);
    CHECK(0xffffffff, manual);
    padsOn(0x22, 0x22);
    padsOff();
)

#if WRITES
#define FILE_A "BIMEMTEST-A"
#define FILE_B "BIMEMTEST-B"
#define FILE_C "BIMEMTEST-C"
#define X20 "BIMEMTEST-0123456789"
#define X25 "BIMEMTEST-0123456789ABCDE"

CESTER_TEST(card_format, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        int filled = put(36, 36);
        int r = format();
        int error = CU(getErrno)();
        int good = 0;
        for (int s = 0; s < 36; s++) {
            int e = sectorRead(PORT, s, s_big);
            if (e == DONE && isEmptyFrame(s, s_big)) {
                good++;
            } else {
                LOG("OBS   sector %d, event %d: ", s, e);
                hex(s_big, 128);
            }
        }
        int kept = sectorHolds(36, 36);
        OBS("C4", "format %x, error %x, sectors 0 to 35 as in the format %d", r, error, good);
        OBS("C5", "sector 36 kept %d", filled && kept);
        CHECK(1, r);
        CHECK(36, good);
        CHECK(1, filled && kept);
    }
)

CESTER_TEST(card_bu_init, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready && s_bothSafe) {
        put(0x3f, 63);
        int r = CU(buInit)();
        int e = sectorRead(PORT, 0x3f, s_big);
        OBS("C6", "_bu_init %x, sector 3Fh: event %d, a copy of sector 0 %d, as it was %d", r, e, isEmptyFrame(0, s_big), holds(s_big, 63));
        CHECK(0, r);
        CHECK(DONE, e);
        CHECK(1, isEmptyFrame(0, s_big));
    }
)

CESTER_TEST(card_directory, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        format();
        int fd = create(FILE_A, 3);
        OBS("C7", "create 3 blocks %d, error %x", fd, s_errno);
        CHECK(1, fd >= 0);
        CHECK(1, entryIs(1, 0x51, 0x6000, 1, FILE_A));
        CHECK(1, entryIs(2, 0x52, 0, 2, ""));
        CHECK(1, entryIs(3, 0x53, 0, 0xffff, ""));
        CHECK(1, entryIs(4, 0xa0, 0, 0xffff, ""));
        int count = list("*");
        int entry1c = (int)s_entry.next;
        int again = create(FILE_A, 1);
        OBS("C11", "create an existing name %d, error %x", again, s_errno);
        CHECK(-1, again);
        CHECK(0x11, s_errno);
        int missing = tryOpen(PORT, FILE_B, PSXF_READ);
        int error1 = s_errno;
        int large = create(FILE_B, 16);
        OBS("C12", "open a missing name %d, error %x, create 16 blocks %d, error %x", missing, error1, large, s_errno);
        CHECK(-1, missing);
        CHECK(2, error1);
        CHECK(-1, large);
        CHECK(0x1c, s_errno);
        int r = CU(erase)(path(PORT, FILE_A));
        OBS("C8", "erase %x, error %x, listed %d, word 1Ch %08x", r, CU(getErrno)(), count, entry1c);
        CHECK(1, r);
        CHECK(1, count);
        CHECK(0xaaaaaaaa, entry1c);
        CHECK(1, entryIs(1, 0xa1, 0x6000, 1, FILE_A));
        CHECK(1, entryIs(2, 0xa2, 0, 2, ""));
        CHECK(1, entryIs(3, 0xa3, 0, 0xffff, ""));
        CHECK(1, entryIs(4, 0xa0, 0, 0xffff, ""));
        r = CU(erase)(path(PORT, FILE_A));
        int error2 = CU(getErrno)();
        OBS("C41", "erase it again %x, error %x", r, error2);
        CHECK(0, r);
        CHECK(2, error2);
    }
)

// The functions of the device, called with a file block of the program's. They
// answer 0 for success, unlike the calls for programs.
CESTER_BODY(
    static struct File s_block;
    static void device(const char *what, int function, const void *a, const void *b, const void *c, int result, int error) {
        s_block.errno = 77;
        int r = ((int (*)(struct File *, const void *, const void *, const void *))((volatile uint32_t *)0x80000200)[function])(&s_block, a, b, c);
        OBS("C42", "%s %x, error %x", what, r, s_block.errno);
        CHECK(result, r);
        CHECK(error, s_block.errno);
    }
)
CESTER_TEST(card_device_functions, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        s_block.deviceId = PORT;
        s_block.flags = PSXF_READ | PSXF_WRITE;
        s_block.offset = 0;
        device("format", 0x6d, 0, 0, 0, 0, 0);
        device("open a missing name", 0x65, FILE_A, (void *)PSXF_READ, 0, 1, 2);
        device("create", 0x65, FILE_A, (void *)(0x10000 | PSXF_CREAT), 0, 0, 0);
        CHECK(0x2000, s_block.length);
        CHECK(0, s_block.LBA);
        device("create it again", 0x65, FILE_A, (void *)(0x10000 | PSXF_CREAT), 0, 1, 0x11);
        fill(s_big, 0x100, 5);
        device("write", 0x67, s_big, (void *)0x100, 0, 0x100, 0);
        CHECK(0x100, s_block.offset);
        clear(s_big, 0x100, 0);
        s_block.offset = 0;
        device("read", 0x66, s_big, (void *)0x100, 0, 0x100, 0);
        CHECK(0x100, s_block.offset);
        CHECK(1, holds(s_big, 5));
        s_block.offset = 5;
        device("read from 5", 0x66, s_big, (void *)0x80, 0, -1, 0x16);
        s_block.offset = 0x2000;
        device("read at the end", 0x66, s_big, (void *)0x80, 0, -1, 0x16);
        device("rename", 0x6e, FILE_A, &s_block, FILE_B, 0, 0);
        device("rename a missing name", 0x6e, FILE_A, &s_block, FILE_C, 1, 2);
        device("list", 0x69, "*", &s_entry, 0, (int)&s_entry, 0);
        CHECK(1, isEntry(FILE_B));
        device("list more", 0x6a, &s_entry, 0, 0, 0, 2);
        device("erase", 0x6b, FILE_B, 0, 0, 0, 0);
        device("erase it again", 0x6b, FILE_B, 0, 0, 1, 2);
        device("undelete", 0x6c, FILE_B, 0, 0, 0, 0);
        device("undelete it again", 0x6c, FILE_B, 0, 0, 1, 0x11);
        device("close", 0x68, 0, 0, 0, 0, 77);
        // While the card is asked for something.
        poll();
        CU(cardInfo)(PORT);
        device("busy open", 0x65, FILE_B, (void *)PSXF_READ, 0, 1, 0x10);
        device("busy read", 0x66, s_big, (void *)0x80, 0, -1, 0x10);
        device("busy write", 0x67, s_big, (void *)0x80, 0, -1, 0x10);
        device("busy list", 0x69, "*", &s_entry, 0, 0, 0x10);
        device("busy erase", 0x6b, FILE_B, 0, 0, 1, 0x10);
        device("busy format", 0x6d, 0, 0, 0, 1, 0x10);
        device("busy close", 0x68, 0, 0, 0, 1, 77);
        settle(PORT);
        poll();
        // What the card handler calls at the end of a sector, with nothing
        // going on, delivers no event of the device.
        static const uint8_t ends[] = {0xa7, 0xa8, 0xa9, 0xaa, 0xae};
        for (int i = 0; i < 5; i++) ((void (*)(void))((volatile uint32_t *)0x80000200)[ends[i]])();
        CHECK(0, poll() & 0xff00);
    }
)

CESTER_TEST(card_names, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        format();
        int fd = create(X20, 1);
        // The end of a name of 20 characters lands on the attribute.
        struct DirEntry *e = first("*");
        OBS("C9", "create %d, firstfile %d, name %d, attribute %x, size %x", fd, e == &s_entry, isEntry(X20), s_entry.attributes, s_entry.size);
        CHECK(1, fd >= 0);
        CHECK(1, e == &s_entry);
        CHECK(1, isEntry(X20));
        CHECK(0, s_entry.attributes);
        CHECK(0x2000, s_entry.size);
        create(FILE_B, 1);
        e = first("*");
        int lba1 = s_entry.LBA;
        clear((uint8_t *)&s_entry, sizeof(s_entry), 0xaa);
        e = CU(nextFile)(&s_entry);
        OBS("C10", "the first at %x, the second at %x, attribute %x, size %x, words at 1Ch %08x, 24h %08x", lba1, s_entry.LBA, s_entry.attributes, s_entry.size, (uint32_t)s_entry.next, *(uint32_t *)s_entry.fourcc);
        CHECK(0x40, lba1);
        CHECK(0x80, s_entry.LBA);
        CHECK(0x50, s_entry.attributes);
        CHECK(0x2000, s_entry.size);
        CHECK(0xaaaaaaaa, s_entry.next);
        CHECK(0xaaaaaaaa, *(uint32_t *)s_entry.fourcc);
        format();
        fd = create(X25, 1);
        int by25 = tryOpen(PORT, X25, PSXF_READ);
        int by20 = tryOpen(PORT, X20, PSXF_READ);
        OBS("C13", "create with 25 characters %d, open with them %d, with 20 %d", fd, by25, by20);
        CHECK(1, fd >= 0);
        CHECK(-1, by25);
        CHECK(1, by20 >= 0);
        CHECK(1, entryIs(1, 0x51, 0x2000, 0xffff, X20));
        CHECK(1, list("*"));
        format();
        create(FILE_A, 1);
        create(FILE_B, 1);
        int r = CU(rename)(path(PORT, FILE_A), path(PORT, X25));
        int error = CU(getErrno)();
        int openB = tryOpen(PORT, FILE_B, PSXF_READ);
        by25 = tryOpen(PORT, X25, PSXF_READ);
        by20 = tryOpen(PORT, X20, PSXF_READ);
        OBS("C13", "rename to 25 characters %x, error %x, open the next file %d, with 25 %d, with 20 %d", r, error, openB, by25, by20);
        readEntry(1);
        CHECK(1, entryIs(2, 0x51, 0x2000, 0xffff, FILE_B));
        int before = list("*");
        CU(cardLoad)(PORT);
        settleBu(0x8000);
        int after = list("*");
        OBS("C13", "files %d, after _card_load %d", before, after);
        CHECK(1, r);
        // The retail kernel copies the whole name, over the state of the next
        // file in its memory, and cannot find that one any more.
        if (isOpenBiosPresent()) {
            CHECK(1, openB >= 0);
            CHECK(1, by20 >= 0);
            CHECK(-1, by25);
            CHECK(2, before);
            CHECK(2, after);
            CHECK(1, list(X20 "?????"));
            CHECK(0, list(X25));
        }
    }
)

CESTER_TEST(card_rename, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        format();
        create(X20, 1);
        create(FILE_B, 1);
        int r = CU(rename)(path(PORT, X20), path(PORT, FILE_A));
        int count = list("*");
        OBS("C26", "rename %x, files %d", r, count);
        CHECK(1, r);
        CHECK(2, count);
        CHECK(1, entryIs(1, 0x51, 0x2000, 0xffff, FILE_A));
        int tail = same(s_frame + 22, (const uint8_t *)"23456789", 9);
        CHECK(1, tail);
        r = CU(rename)(path(PORT, FILE_A), path(PORT, FILE_B));
        int error1 = CU(getErrno)();
        int r2 = CU(rename)(path(PORT, X20), path(PORT, FILE_C));
        int error2 = CU(getErrno)();
        int r3 = CU(rename)(path(PORT, X20), path(PORT, FILE_B));
        int error3 = CU(getErrno)();
        OBS("C27", "to an existing name %x, error %x, missing to new %x, error %x, missing to existing %x, error %x", r, error1, r2, error2, r3, error3);
        CHECK(0, r);
        CHECK(0x11, error1);
        CHECK(0, r2);
        CHECK(2, error2);
        CHECK(0, r3);
        CHECK(0x11, error3);
        // Two names that are the same in their first 20 characters.
        format();
        create(X20, 1);
        create(FILE_B, 1);
        r = CU(rename)(path(PORT, FILE_B), path(PORT, X25));
        error1 = CU(getErrno)();
        int same20 = entryIs(2, 0x51, 0x2000, 0xffff, X20);
        OBS("C27", "to 25 characters of which 20 exist %x, error %x, the same name twice %d", r, error1, same20);
        // The retail kernel stores 22 characters, and the rest over its memory.
        if (isOpenBiosPresent()) {
            CHECK(0, r);
            CHECK(0x11, error1);
            CHECK(1, entryIs(2, 0x51, 0x2000, 0xffff, FILE_B));
            CHECK(1, list(X20));
            // Nor to its own name.
            r = CU(rename)(path(PORT, X20), path(PORT, X25));
            CHECK(0, r);
        }
        // Creating a file compares all of the name, and stores 20 characters.
        format();
        create(X20, 1);
        int fd = create(X25, 1);
        OBS("C13", "create with 25 characters of which 20 exist %d, files %d", fd, list(X20));
    }
)

CESTER_BODY(
    // Two files with a hole between them, then one that fills the hole and goes
    // on behind the second: C in blocks 1 and 3, B in block 2.
    static int splitFile(void) {
        format();
        create(FILE_A, 1);
        create(FILE_B, 1);
        CU(erase)(path(PORT, FILE_A));
        return create(FILE_C, 2);
    }
)

CESTER_TEST(card_split_file, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        int fd = splitFile();
        OBS("C14", "create %d", fd);
        CHECK(1, entryIs(1, 0x51, 0x4000, 2, FILE_C));
        CHECK(1, entryIs(2, 0x51, 0x2000, 0xffff, FILE_B));
        CHECK(1, entryIs(3, 0x53, 0, 0xffff, ""));
        int good = put(2 * 64, 7);
        for (int s = 0; s < 65; s++) good += put(s < 64 ? 64 + s : 3 * 64, 1000 + s);
        fill(s_big, 128, 20);
        fill(s_big + 128, 128, 21);
        fd = syscall_open(path(PORT, FILE_C), PSXF_WRITE);
        CU(lseek)(fd, 0x1f80, 0);
        int n = syscall_write(fd, s_big, 0x100);
        syscall_close(fd);
        int last = sectorHolds(64 + 63, 20);
        int intact = sectorHolds(2 * 64, 7);
        int right = sectorHolds(3 * 64, 21);
        OBS("C14", "%d sectors filled, write 100h at 1F80h %x, first half %d, second half %d, the other file intact %d", good, n, last, right, intact);
        CHECK(66, good);
        CHECK(0x100, n);
        CHECK(1, last);
        CHECK(1, right);
        CHECK(1, intact);
        put(2 * 64, 7);
        put(3 * 64, 21);
        fd = syscall_open(path(PORT, FILE_C), PSXF_READ);
        CU(lseek)(fd, 0x80, 0);
        clear(s_big, sizeof(s_big), 0xaa);
        uint32_t start = lines();
        n = syscall_read(fd, s_big, 0x2000);
        uint32_t took = since(start);
        syscall_close(fd);
        good = 0;
        for (int s = 0; s < 62; s++) good += holds(s_big + s * 128, 1001 + s);
        good += holds(s_big + 62 * 128, 20);
        good += holds(s_big + 63 * 128, 21);
        OBS("C15", "read 2000h at 80h %x, good sectors %d, %d Vblanks", n, good, frames(took));
        CHECK(0x2000, n);
        CHECK(64, good);
        fd = syscall_open(path(PORT, FILE_C), PSXF_READ | PSXF_ASYNC);
        CU(lseek)(fd, 0x1f80, 0);
        clear(s_big, 0x100, 0xaa);
        poll();
        n = syscall_read(fd, s_big, 0x100);
        uint32_t came = settleBu(6000);
        syscall_close(fd);
        OBS("C42", "the same asynchronous %x, events %04x, data %d %d", n, came, holds(s_big, 20), holds(s_big + 128, 21));
        CHECK(0, n);
        CHECK(0x0101, came);
        CHECK(1, holds(s_big, 20));
        CHECK(1, holds(s_big + 128, 21));
    }
)

CESTER_TEST(card_positions, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        format();
        create(FILE_A, 1);
        int fd = syscall_open(path(PORT, FILE_A), PSXF_READ);
        CU(lseek)(fd, 0x40, 0);
        int r1 = syscall_read(fd, s_big, 0x80);
        int error1 = CU(getErrno)();
        CU(lseek)(fd, 0x2000, 0);
        int r2 = syscall_read(fd, s_big, 0x80);
        int error2 = CU(getErrno)();
        CU(lseek)(fd, 0, 0);
        uint32_t start = lines();
        int r3 = syscall_read(fd, s_big, 0x400);
        uint32_t took = since(start);
        int closed = syscall_close(fd);
        OBS("C16", "read at 40h %x, error %x, at the end %x, error %x", r1, error1, r2, error2);
        CHECK(-1, r1);
        CHECK(0x16, error1);
        CHECK(-1, r2);
        CHECK(0x16, error2);
        OBS("C36", "read 8 sectors %x, %d Vblanks", r3, frames(took));
        CHECK(0x400, r3);
        CHECK(1, frames(took) >= 14 && frames(took) <= 18);
        start = lines();
        int fd1 = syscall_open(path(PORT, FILE_A), PSXF_READ);
        uint32_t took1 = since(start);
        syscall_close(fd1);
        start = lines();
        int fd2 = syscall_open(path(PORT, FILE_A), PSXF_READ | PSXF_ASYNC);
        uint32_t took2 = since(start);
        syscall_close(fd2);
        OBS("C37", "open %d Vblanks, asynchronous open %d lines", frames(took1), took2);
        CHECK(1, frames(took1) >= 1 && frames(took1) <= 3);
        cester_assert_uint_lt(took2, 200);
        OBS("C38", "close %d of %d", closed, fd);
        CHECK(fd, closed);
    }
)

CESTER_TEST(card_busy_device, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        for (int s = 0; s < 8; s++) put(64 + s, 2000 + s);
        int fd = syscall_open(path(PORT, FILE_A), PSXF_READ | PSXF_ASYNC);
        clear(s_big, 0x800, 0xaa);
        poll();
        int r1 = syscall_read(fd, s_big, 0x400);
        int r2 = syscall_read(fd, s_big + 0x400, 0x80);
        int error = CU(getError)(fd);
        int r3 = syscall_write(fd, s_big + 0x400, 0x80);
        int error3 = CU(getError)(fd);
        int opened = tryOpen(PORT, FILE_A, PSXF_READ);
        int openError = s_errno;
        struct DirEntry *e = CU(firstFile)(path(PORT, "*"), &s_entry);
        int firstError = CU(getErrno)();
        int closed = syscall_close(fd);
        int closeError = CU(getErrno)();
        uint32_t came = settleBu(0x6000);
        int good = 0;
        for (int s = 0; s < 8; s++) good += holds(s_big + s * 128, 2000 + s);
        int closedLater = closed == fd ? -2 : syscall_close(fd);
        OBS("C17", "asynchronous read %x, a second %x, error %x, a write %x, error %x, events %04x, %d good", r1, r2, error, r3, error3, came, good);
        CHECK(0, r1);
        CHECK(-1, r2);
        CHECK(0x10, error);
        CHECK(-1, r3);
        CHECK(0x10, error3);
        CHECK(0x0101, came);
        CHECK(8, good);
        OBS("C43", "meanwhile open %d, error %x, firstfile %x, error %x", opened, openError, e, firstError);
        CHECK(-1, opened);
        CHECK(0x10, openError);
        CHECK(0, e);
        CHECK(0x10, firstError);
        OBS("C38", "close meanwhile %d of %d, error %x, afterwards %d", closed, fd, closeError, closedLater);
        CHECK(-1, closed);
        CHECK(0x10, closeError);
        CHECK(-1, closedLater);
    }
)

CESTER_TEST(card_async_write, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        int fd = syscall_open(path(PORT, FILE_A), PSXF_WRITE | PSXF_ASYNC);
        uint32_t own = syscall_openEvent(fd, 4, 0x2000, 0);
        syscall_enableEvent(own);
        fill(s_big, 128, 30);
        poll();
        int r = syscall_write(fd, s_big, 0x80);
        uint32_t came = settleBu(6000);
        int file = syscall_testEvent(own);
        syscall_closeEvent(own);
        syscall_close(fd);
        OBS("C18", "asynchronous write %x, events %04x, event of the file %d, written %d", r, came, file, sectorHolds(64, 30));
        CHECK(0, r);
        CHECK(0x0101, came);
        CHECK(1, file);
        CHECK(1, sectorHolds(64, 30));
        fd = syscall_open(path(PORT, FILE_A), PSXF_READ | PSXF_ASYNC);
        r = syscall_read(fd, s_big, 0);
        came = settleBu(600);
        syscall_close(fd);
        OBS("C19", "asynchronous read of nothing %x, events %04x", r, came);
        CHECK(0, r);
        CHECK(0x0100, came);
        poll();
        uint32_t start = lines();
        r = CU(cardLoad)(PORT);
        came = settleBu(0x8000);
        uint32_t took = since(start);
        OBS("C20", "_card_load %x, events %04x, %d Vblanks", r, came, frames(took));
        CHECK(1, r);
        CHECK(0x0101, came);
        CHECK(1, frames(took) >= 68 && frames(took) <= 80);
    }
)

CESTER_TEST(card_shared_slot, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        for (int s = 0; s < 4; s++) put(64 + s, 2000 + s);
        put(100, 100);
        int fd = syscall_open(path(PORT, FILE_A), PSXF_READ | PSXF_ASYNC);
        clear(s_big, 0x400, 0xaa);
        poll();
        enterCriticalSection();
        int raw = syscall_mcReadSector(PORT, 100, s_big + 0x200);
        int r = syscall_read(fd, s_big, 0x100);
        int error = CU(getError)(fd);
        leaveCriticalSection();
        uint32_t came = settleBu(1600);
        int after = syscall_close(fd);
        int first1 = isAll(s_big, 128, 0xaa) ? 0 : holds(s_big, 2000) ? 1 : 2;
        int second1 = isAll(s_big + 128, 128, 0xaa) ? 0 : holds(s_big + 128, 2001) ? 1 : 2;
        OBS("C34", "sector call %x, file read behind it %x, error %x, events %04x, close %d of %d, halves %d %d, sector %d", raw, r, error, came, after, fd, first1, second1, holds(s_big + 0x200, 100));
        CHECK(1, raw);
        CHECK(-1, r);
        CHECK(0x10, error);
        CHECK(0x0101, came);
        CHECK(fd, after);
        CHECK(0, first1);
        CHECK(1, second1);
        CHECK(1, holds(s_big + 0x200, 100));
        if (after != fd) syscall_close(fd);
        fd = syscall_open(path(PORT, FILE_A), PSXF_READ | PSXF_ASYNC);
        clear(s_big, 0x400, 0xaa);
        poll();
        enterCriticalSection();
        r = syscall_read(fd, s_big, 0x200);
        int info = CU(cardInfo)(PORT);
        leaveCriticalSection();
        came = settleBu(6000);
        waitVblanks(8);
        came |= poll() << 16;
        after = syscall_close(fd);
        int good = 0;
        for (int s = 0; s < 4; s++) good += holds(s_big + s * 128, 2000 + s);
        // The refused call makes the device forget the transfer.
        OBS("C35", "file read %x, _card_info behind it %x, events %08x, good sectors %d, close %d of %d", r, info, came, good, after, fd);
        CHECK(0, r);
        CHECK(0, info);
        CHECK(0x0001, came);
        CHECK(1, good);
        CHECK(fd, after);
        if (after != fd) syscall_close(fd);
    }
)

CESTER_TEST(card_patterns, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        format();
        create(FILE_A "1", 1);
        create(FILE_A "2", 1);
        create(FILE_C, 1);
        int all = list(FILE_A "*");
        int suffix = list("*2");
        int any = list("BIMEMTEST-??");
        int empty = list("");
        int one = list("BIMEMTEST-A");
        OBS("C25", "A* %d, *2 %d, ?? %d, nothing %d, a prefix %d", all, suffix, any, empty, one);
        CHECK(2, all);
        CHECK(3, suffix);
        CHECK(3, any);
        CHECK(3, empty);
        CHECK(0, one);
        int q1 = tryOpen(PORT, "BIMEMTEST-A1????", PSXF_READ);
        int q2 = tryOpen(PORT, "BIMEMTEST-A?", PSXF_READ);
        int q3 = tryOpen(PORT, "*", PSXF_READ);
        int q4 = tryOpen(PORT, "BIMEMTEST-A", PSXF_READ);
        OBS("C24", "open with trailing ? %d, a ? %d, * %d, a prefix %d", q1 >= 0, q2 >= 0, q3, q4);
        CHECK(1, q1 >= 0);
        CHECK(1, q2 >= 0);
        CHECK(-1, q3);
        CHECK(-1, q4);
        struct DirEntry *e = first("*");
        tryOpen(PORT, FILE_C, PSXF_READ);
        e = CU(nextFile)(&s_entry);
        OBS("C31", "nextfile after an open %d", e != 0);
        CHECK(0, e);
        e = first("*");
        tryOpen(PORT, FILE_C, PSXF_READ | PSXF_ASYNC);
        e = CU(nextFile)(&s_entry);
        OBS("C31", "nextfile after an asynchronous open %d", e != 0);
        CHECK(0, e);
    }
)

CESTER_TEST(card_deleted_files, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        format();
        create(FILE_A, 1);
        create(FILE_B, 1);
        CU(erase)(path(PORT, FILE_A));
        syscall_setDeviceStatus(1);
        int count = list("*");
        int mode = syscall_getDeviceStatus();
        OBS("C28", "deleted files %d, find mode afterwards %x", count, mode);
        CHECK(1, count);
        CHECK(1, mode);
        syscall_setDeviceStatus(1);
        int r = CU(erase)(path(PORT, "BIMEMTEST-N"));
        int error = CU(getErrno)();
        mode = syscall_getDeviceStatus();
        OBS("C29", "erase a missing name %x, error %x, find mode %x", r, error, mode);
        CHECK(0, r);
        CHECK(2, error);
        CHECK(0, mode);
        CU(cardLoad)(PORT);
        settleBu(0x8000);
        syscall_setDeviceStatus(1);
        count = list("*");
        syscall_setDeviceStatus(0);
        OBS("C30", "deleted files after _card_load %d", count);
        CHECK(0, count);
        int fd = create(FILE_C, 0);
        OBS("C32", "create with 0 blocks %d, error %x", fd, s_errno);
        CHECK(1, fd >= 0);
        CHECK(1, entryIs(1, 0x51, 0, 0xffff, FILE_C));
        CHECK(1, entryIs(2, 0x51, 0x2000, 0xffff, FILE_B));
        CHECK(1, entryIs(3, 0xa0, 0, 0xffff, ""));
        format();
        create(FILE_A, 1);
        create(FILE_B, 1);
        CU(erase)(path(PORT, FILE_A));
        CU(erase)(path(PORT, FILE_B));
        fd = create(FILE_C, 2);
        OBS("C33", "create over two deleted files %d", fd);
        CHECK(1, entryIs(1, 0x51, 0x4000, 1, FILE_C));
        // The second block keeps the size and the name of the deleted file.
        CHECK(1, entryIs(2, 0x53, 0x2000, 0xffff, FILE_B));
    }
)

CESTER_TEST(card_getc_putc, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        format();
        create(FILE_A, 1);
        put(64, 5);
        int fd = syscall_open(path(PORT, FILE_A), PSXF_READ | PSXF_WRITE);
        int c = CU(getc)(fd);
        int error1 = CU(getErrno)();
        int r = CU(putc)('x', fd);
        int error2 = CU(getErrno)();
        int position = CU(lseek)(fd, 0, 1);
        syscall_close(fd);
        OBS("C40", "getc %x, error %x, putc %x, error %x, position %x, sector kept %d", c, error1, r, error2, position, sectorHolds(64, 5));
        CHECK(0xffffffff, c);
        CHECK(0, r);
        CHECK(0, position);
        CHECK(1, sectorHolds(64, 5));
    }
)

// Sector 0 is empty for a while in here.
CESTER_TEST(card_not_formatted, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        format();
        clear(s_frame, 128, 0);
        sectorWrite(PORT, 0, s_frame);
        int fd = tryOpen(PORT, "BIMEMTEST-X", PSXF_READ);
        int error1 = s_errno;
        struct DirEntry *e = first("*");
        int error2 = CU(getErrno)();
        int kept = sectorRead(PORT, 0, s_frame) == DONE && isAll(s_frame, 128, 0);
        OBS("C23", "open %d, error %x, firstfile %x, error %x, sector 0 still empty %d", fd, error1, e, error2, kept);
        CHECK(-1, fd);
        CHECK(0x10, error1);
        CHECK(0, e);
        CHECK(0x10, error2);
        CHECK(1, kept);
        CU(cardAuto)(1);
        poll();
        int r = CU(cardLoad)(PORT);
        uint32_t came = settleBu(0x8000);
        kept = sectorRead(PORT, 0, s_frame) == DONE && isAll(s_frame, 128, 0);
        OBS("C21", "_card_load with auto format on %x, events %04x, sector 0 still empty %d", r, came, kept);
        CHECK(1, r);
        CHECK(0x0801, came);
        CHECK(1, kept);
        fd = tryOpen(PORT, "BIMEMTEST-X", PSXF_READ);
        CU(cardAuto)(0);
        int formatted = sectorRead(PORT, 0, s_big) == DONE && isEmptyFrame(0, s_big);
        OBS("C22", "open with auto format on %d, error %x, sector 0 formatted %d", fd, s_errno, formatted);
        CHECK(-1, fd);
        CHECK(2, s_errno);
        CHECK(1, formatted);
        format();
    }
)

CESTER_TEST(card_write_test_and_undelete, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        format();
        create(FILE_A, 3);
        create(FILE_B, 1);
        CU(erase)(path(PORT, FILE_A));
        syscall_setDeviceStatus(0);
        int r = CU(undelete)(path(PORT, FILE_A));
        int error = CU(getErrno)();
        int mode = syscall_getDeviceStatus();
        int opened = tryOpen(PORT, FILE_A, PSXF_READ);
        OBS("C39", "undelete %x, error %x, find mode %x, open %d", r, error, mode, opened);
        CHECK(1, r);
        CHECK(0, mode);
        CHECK(1, opened >= 0);
        CHECK(1, entryIs(1, 0x51, 0x6000, 1, FILE_A));
        CHECK(1, entryIs(2, 0x52, 0, 2, ""));
        CHECK(1, entryIs(3, 0x53, 0, 0xffff, ""));
        CHECK(1, entryIs(4, 0x51, 0x2000, 0xffff, FILE_B));
        int r1 = CU(undelete)(path(PORT, "BIMEMTEST-N"));
        int error1 = CU(getErrno)();
        int mode1 = syscall_getDeviceStatus();
        int r2 = CU(undelete)(path(PORT, FILE_B));
        int error2 = CU(getErrno)();
        OBS("C39", "undelete a missing name %x, error %x, find mode %x, a live one %x, error %x", r1, error1, mode1, r2, error2);
        CHECK(0, r1);
        CHECK(2, error1);
        CHECK(0, mode1);
        CHECK(0, r2);
        CHECK(0x11, error2);
        CU(erase)(path(PORT, FILE_A));
        create(FILE_C, 1);
        r1 = CU(undelete)(path(PORT, FILE_A));
        error1 = CU(getErrno)();
        OBS("C39", "undelete a file whose first block is gone %x, error %x", r1, error1);
        CHECK(0, r1);
        CHECK(2, error1);
        CHECK(1, entryIs(1, 0x51, 0x2000, 0xffff, FILE_C));
        CHECK(1, entryIs(2, 0xa2, 0, 2, ""));
        CHECK(1, entryIs(3, 0xa3, 0, 0xffff, ""));
        CHECK(1, entryIs(4, 0x51, 0x2000, 0xffff, FILE_B));
        format();
        create(FILE_A, 1);
        CU(erase)(path(PORT, FILE_A));
        create(FILE_B, 1);
        create(FILE_A, 1);
        r1 = CU(undelete)(path(PORT, FILE_A));
        error1 = CU(getErrno)();
        OBS("C39", "undelete a name that is live again %x, error %x", r1, error1);
        CHECK(0, r1);
        CHECK(0x11, error1);
        put(0x3f, 63);
        poll();
        r = CU(cardWriteTest)(PORT);
        int status = CU(cardStatus)(SLOT);
        uint32_t came = settle(PORT);
        int e = sectorRead(PORT, 0x3f, s_big);
        OBS("C44", "card_write_test %x, status %02x, events %04x, sector 3Fh: event %d, as it was %d", r, status, came, e, holds(s_big, 63));
        CHECK(1, r);
        CHECK(4, status);
        CHECK(0x0101, came);
        CHECK(DONE, e);
        CHECK(0, holds(s_big, 63));
        hex(s_big, 128);
    }
)
#endif

CESTER_TEST(undelete_without_a_card, ti,
    CHECK_EMPTY_SLOT();
    if (s_empty >= 0) {
        int r = CU(undelete)(path(s_empty, "BIMEMTEST-X"));
        int error = CU(getErrno)();
        OBS("A23", "undelete %x, error %x", r, error);
        CHECK(0, r);
        CHECK(0x10, error);
        poll();
        // SCPH-1000 has no such call.
        if (((volatile uint32_t *)0x80000200)[0xaf]) {
            r = CU(cardWriteTest)(s_empty);
            int busy = CU(cardStatus)(s_empty >> 4);
            uint32_t came = settle(s_empty);
            OBS("A25", "card_write_test %x, status %02x, events %04x, status %02x", r, busy, came, CU(cardStatus)(s_empty >> 4));
            CHECK(1, r);
            CHECK(4, busy);
            CHECK(0x0404, came);
        }
    }
)

CESTER_TEST(remove_the_device, ti,
    int removed = CU(delDrv)("bu");
    int again = CU(delDrv)("bu");
    int fd = syscall_open(path(PORT, "BIMEMTEST-X"), PSXF_READ);
    int error = CU(getErrno)();
    uint32_t came = 0;
    int info = -1;
    if (s_empty >= 0) {
        poll();
        info = CU(cardInfo)(s_empty);
        came = settle(s_empty);
    }
    int added = syscall_addMemoryCardDevice();
    OBS("A24", "DelDrv %x, again %x, open %d, error %x, _card_info %x, events %04x, AddMemCardDevice %x", removed, again, fd, error, info, came, added);
    CHECK(1, removed);
    CHECK(0, again);
    CHECK(-1, fd);
    CHECK(0x13, error);
    CHECK(1, added);
    if (s_empty >= 0) {
        CHECK(1, info);
        CHECK(0x0404, came);
        fd = tryOpen(s_empty, "BIMEMTEST-X", PSXF_READ);
        OBS("A24", "then open %d, error %x", fd, s_errno);
        CHECK(-1, fd);
        CHECK(0x10, s_errno);
    }
)

#if WRITES
CESTER_TEST(leave_it_empty, ti,
    cester_assert_int_eq(1, s_testCard);
    if (s_testCard) {
        int good = 0;
        format();
        for (int s = 0; s < 36; s++) good += sectorRead(PORT, s, s_big) == DONE && isEmptyFrame(s, s_big);
        LOG("OBS P the card is empty and formatted, %d good sectors\n", good);
        cester_assert_int_eq(36, good);
    }
)
#endif

CESTER_TEST(stop, ti,
    CU(stopCard)();
    closeCardEvents();
    for (int i = 0; i < 2; i++) syscall_closeEvent(s_other[i]);
)
