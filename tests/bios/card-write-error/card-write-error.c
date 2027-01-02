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

// What the kernel makes of a card that says its last write failed, which a card
// does while it takes the next command. The kernel then writes the sector before
// again, to one of the spare sectors 36 to 55, and notes in sectors 16 to 35
// which one that stands for. Only the emulator can make a card say so, through
// setup.lua, so this runs nowhere else. It passes on the SCPH-5501's image too.
//
// THIS TEST ERASES BOTH CARDS.

#include <stdint.h>

#include "common/hardware/hwregs.h"
#include "common/hardware/pcsxhw.h"
#include "common/kernel/openbios.h"
#include "common/psxlibc/stdio.h"
#include "tests/bios/memcard-files/card-util.h"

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
    static uint8_t s_frame[128];
    static uint8_t s_big[0x400];

    static uint32_t lines(void) { return COUNTERS[1].value & 0xffff; }
    static uint32_t since(uint32_t start) { return (lines() - start) & 0xffff; }
    static void waitLines(uint32_t count) {
        uint32_t start = lines();
        for (uint32_t spin = 0; spin < 0x800000 && since(start) < count; spin++) __asm__ volatile("" : : : "memory");
    }

    // s_hw and s_bu of card-util.h, and the one of the failed write.
    static uint32_t s_writeFailed;
    static uint32_t poll(void) {
        uint32_t came = 0;
        for (int i = 0; i < EVENTS; i++) {
            if (syscall_testEvent(s_hw[i])) came |= 1 << i;
            if (syscall_testEvent(s_bu[i])) came |= 0x100 << i;
        }
        if (syscall_testEvent(s_writeFailed)) came |= 0x20;
        return came;
    }
    static uint32_t settle(uint32_t limit, uint32_t wanted) {
        uint32_t came = 0;
        uint32_t start = lines();
        while (since(start) < limit && !(came & wanted)) came |= poll();
        start = lines();
        while (since(start) < 1000) came |= poll();
        return came;
    }

    static void fill(uint8_t *buf, uint32_t seed) {
        uint32_t x = seed * 2654435761u + 7;
        for (uint32_t i = 0; i < 128; i++) {
            x = x * 1103515245u + 12345u;
            buf[i] = (uint8_t)(x >> 16);
        }
    }
    static int holds(const uint8_t *buf, uint32_t seed) {
        uint8_t expected[128];
        fill(expected, seed);
        for (int i = 0; i < 128; i++) if (buf[i] != expected[i]) return 0;
        return 1;
    }
    static void clearBig(void) { for (int i = 0; i < sizeof(s_big); i++) s_big[i] = 0; }
    static int put(int port, int sector, uint32_t seed) {
        fill(s_frame, seed);
        return sectorWrite(port, sector, s_frame) == DONE;
    }

    // Which of the fills a sector holds, or 0 and its first bytes.
    static uint32_t what(int port, int sector) {
        int e = sectorRead(port, sector, s_frame);
        for (uint32_t seed = 1; seed < 40; seed++) {
            if (holds(s_frame, seed)) {
                LOG("OBS   sector %d: event %d, fill %d\n", sector, e, seed);
                return seed;
            }
        }
        LOG("OBS   sector %d: event %d, %02x%02x%02x%02x %02x%02x%02x%02x %02x%02x.. %02x\n", sector, e, s_frame[0], s_frame[1], s_frame[2], s_frame[3], s_frame[4], s_frame[5], s_frame[6], s_frame[7], s_frame[8], s_frame[9], s_frame[127]);
        return 0;
    }

    // The sector a spare one stands for, or -1 for none.
    static int standsFor(int port, int spare) {
        what(port, 16 + spare);
        uint8_t x = 0;
        for (int i = 0; i < 128; i++) x ^= s_frame[i];
        if (x) return -2;
        return s_frame[0] | (s_frame[1] << 8) | (s_frame[2] << 16) | (s_frame[3] << 24);
    }

    // The card's flag is set within a frame or two.
    static void failLastWrite(int slot) {
        pcsx_execSlot(slot + 1);
        waitLines(1000);
    }

    // Counts what the driver calls to report an ending, in the A0 table.
    static volatile uint32_t *const s_a0 = (volatile uint32_t *)0x80000200;
    static uint32_t s_originals[5];
    static volatile int s_calls[5];
    static const uint8_t s_callbacks[5] = {0xa7, 0xa8, 0xa9, 0xaa, 0xae};
    static void callback0(void) { s_calls[0]++; ((void (*)(void))s_originals[0])(); }
    static void callback1(void) { s_calls[1]++; ((void (*)(void))s_originals[1])(); }
    static void callback2(void) { s_calls[2]++; ((void (*)(void))s_originals[2])(); }
    static void callback3(void) { s_calls[3]++; ((void (*)(void))s_originals[3])(); }
    static void callback4(void) { s_calls[4]++; ((void (*)(void))s_originals[4])(); }
    static void hook(void) {
        static void (*const callbacks[5])(void) = {callback0, callback1, callback2, callback3, callback4};
        for (int i = 0; i < 5; i++) {
            s_originals[i] = s_a0[s_callbacks[i]];
            s_a0[s_callbacks[i]] = (uint32_t)callbacks[i];
        }
        syscall_flushCache();
    }
    static void unhook(void) { for (int i = 0; i < 5; i++) s_a0[s_callbacks[i]] = s_originals[i]; }
    static void resetCalls(void) { for (int i = 0; i < 5; i++) s_calls[i] = 0; }
    #define CALLS s_calls[0], s_calls[1], s_calls[2], s_calls[3], s_calls[4]

    // B(4Eh) _card_write, with a card that fails the write before the Nth call.
    static volatile int s_writes;
    static volatile int s_failBefore;
    static volatile int s_log;
    static int s_slot;
    static uint32_t s_cardWrite;
    static int failingCardWrite(int port, int sector, const uint8_t *buffer) {
        s_writes++;
        if (s_writes == s_failBefore) failLastWrite(s_slot);
        if (s_log) LOG("OBS   _card_write(%x, %d)\n", port, sector);
        return ((int (*)(int, int, const uint8_t *))s_cardWrite)(port, sector, buffer);
    }
    // B(4Dh), which looks for the error of the last sector.
    static uint32_t s_cardInfo;
    static int failingCardInfo(int port) {
        if (s_failBefore == 5) failLastWrite(s_slot);
        if (s_log) LOG("OBS   _card_info(%x)\n", port);
        return ((int (*)(int))s_cardInfo)(port);
    }
)

CESTER_TEST(write_error, ti,
    COUNTERS[1].mode = 0x100;
    CU(initCard)(0);
    CU(startCard)();
    CU(cardAuto)(0);
    openCardEvents();
    s_writeFailed = syscall_openEvent(0xf0000011, 0x8001, 0x2000, 0);
    syscall_enableEvent(s_writeFailed);
    volatile uint32_t *entry = (volatile uint32_t *)CU(getB0Table)() + 0x4e;
    s_cardWrite = entry[0];
    s_cardInfo = entry[-1];
    for (int slot = 0; slot < 2; slot++) {
        int port = slot << 4;
        const char *name = slot ? "bu10:BIMEMTEST-E" : "bu00:BIMEMTEST-E";
        s_slot = slot;
        CU(format)(slot ? "bu10:" : "bu00:");
        put(port, 100, 1);
        hook();
        failLastWrite(slot);
        fill(s_frame, 2);
        poll();
        resetCalls();
        int r = syscall_mcWriteSector(port, 100, s_frame);
        uint32_t came = settle(1200, 0x2f);
        OBS("W1", "slot %d: _card_write %x, events %04x, status %02x, calls %d %d %d %d %d", slot + 1, r, came, CU(cardStatus)(slot), CALLS);
        CHECK(1, r);
        CHECK(0x20, came);
        CHECK(1, CU(cardStatus)(slot));
        CHECK(1, s_calls[4]);
        CHECK(0, s_calls[0] + s_calls[1] + s_calls[2] + s_calls[3]);
        CHECK(2, what(port, 100));
        failLastWrite(slot);
        poll();
        resetCalls();
        r = CU(cardInfo)(port);
        came = settle(1200, 0x2f);
        OBS("W2", "_card_info %x, events %04x, status %02x, calls %d %d %d %d %d", r, came, CU(cardStatus)(slot), CALLS);
        CHECK(1, r);
        CHECK(0x0202, came);
        CHECK(1, CU(cardStatus)(slot));
        CHECK(1, s_calls[1]);
        poll();
        resetCalls();
        r = syscall_mcReadSector(port, 100, s_frame);
        came = settle(1200, 0x2f);
        OBS("W3", "_card_read %x, events %04x, status %02x, calls %d %d %d %d %d", r, came, CU(cardStatus)(slot), CALLS);
        CHECK(1, r);
        CHECK(0x0001, came);
        // A good write ends the error. It reports it as well, so put would wait
        // for another event.
        syscall_mcWriteSector(port, 100, s_frame);
        settle(1200, 0x2f);
        unhook();
        // The replacement of a sector goes bad as well.
        CU(format)(slot ? "bu10:" : "bu00:");
        syscall_close(syscall_open(name, PSXF_CREAT | (1 << 16)));
        for (int round = 0; round < 3; round++) {
            for (int i = 0; i < 2; i++) fill(s_big + i * 128, 10 + round * 5 + i);
            int fd = syscall_open(name, PSXF_READ | PSXF_WRITE);
            s_writes = 0;
            s_log = 1;
            s_failBefore = 2;
            *entry = (uint32_t)failingCardWrite;
            r = syscall_write(fd, s_big, 256);
            *entry = s_cardWrite;
            s_log = 0;
            CU(lseek)(fd, 0, 0);
            int n = syscall_read(fd, s_big + 512, 256);
            syscall_close(fd);
            OBS("W6", "round %d: write %x, read %x, the data back %d %d", round, r, n, holds(s_big + 512, 10 + round * 5), holds(s_big + 640, 11 + round * 5));
            CHECK(256, r);
            CHECK(256, n);
            CHECK(1, holds(s_big + 512, 10 + round * 5));
            CHECK(1, holds(s_big + 640, 11 + round * 5));
            // On OpenBIOS the entry of the bad spare names that one itself, and
            // the new entry names the sector. The retail kernel has them the
            // other way round, and keeps reading and writing the bad spare.
            int openBios = isOpenBiosPresent();
            CHECK(openBios && round >= 1 ? 36 : 64, standsFor(port, 0));
            CHECK(round < 1 ? -1 : !openBios ? 36 : round == 1 ? 64 : 37, standsFor(port, 1));
            CHECK(round < 2 ? -1 : openBios ? 64 : 36, standsFor(port, 2));
            CHECK(10 + round * 5, what(port, 36 + round));
            if (openBios && round) {
                // What the bad spare holds does not matter.
                put(port, 35 + round, 39);
                fd = syscall_open(name, PSXF_READ);
                syscall_read(fd, s_big, 128);
                syscall_close(fd);
                CHECK(1, holds(s_big, 10 + round * 5));
            }
        }
        // Asynchronous, the error comes with the second or third sector.
        // The third time it is the replacement of the second sector.
        for (int turn = 2; turn < 5; turn++) {
            int again = turn == 4;
            int failed = again ? 3 : turn;
            if (!again) {
                CU(format)(slot ? "bu10:" : "bu00:");
                syscall_close(syscall_open(name, PSXF_CREAT | (1 << 16)));
            }
            for (int i = 0; i < 4; i++) fill(s_big + i * 128, 20 + i);
            int fd = syscall_open(name, PSXF_WRITE | PSXF_ASYNC);
            s_writes = 0;
            s_failBefore = 0;
            s_log = 1;
            *entry = (uint32_t)failingCardWrite;
            poll();
            r = syscall_write(fd, s_big, 4 * 128);
            uint32_t start = lines();
            while (s_writes < failed && since(start) < 6000) __asm__ volatile("" : : : "memory");
            pcsx_execSlot(slot + 1);
            came = settle(6000, 0xff00);
            *entry = s_cardWrite;
            s_log = 0;
            syscall_close(fd);
            OBS("W7", "asynchronous, error with write %d: %x, events %04x", failed, r, came);
            CHECK(0, r);
            CHECK(0x0100, came & 0xff00);
            for (int i = 0; i < 4; i++) CHECK(20 + i, what(port, 64 + i));
            int sector = 64 + failed - 2;
            CHECK(again && isOpenBiosPresent() ? 36 : sector, standsFor(port, 0));
            CHECK(!again ? -1 : isOpenBiosPresent() ? sector : 36, standsFor(port, 1));
            CHECK(20 + failed - 2, what(port, 36 + again));
        }
        // Four sectors, and the card fails one of them, or the last one.
        for (int failed = 0; failed < 6; failed++) {
            CU(format)(slot ? "bu10:" : "bu00:");
            int fd = syscall_open(name, PSXF_CREAT | (1 << 16));
            syscall_close(fd);
            for (int i = 0; i < 6; i++) put(port, 64 + i, 10 + i);
            for (int i = 0; i < 4; i++) fill(s_big + i * 128, 20 + i);
            fd = syscall_open(name, PSXF_WRITE | (failed == 5 ? PSXF_ASYNC : 0));
            hook();
            resetCalls();
            s_writes = 0;
            s_log = 1;
            s_failBefore = failed == 5 ? 0 : failed + 1;
            if (failed == 5) failLastWrite(slot);
            entry[0] = (uint32_t)failingCardWrite;
            if (failed < 5) entry[-1] = (uint32_t)failingCardInfo;
            poll();
            r = syscall_write(fd, s_big, 4 * 128);
            int error = CU(getErrno)();
            came = settle(failed == 5 ? 6000 : 10, 0xff00);
            entry[0] = s_cardWrite;
            entry[-1] = s_cardInfo;
            s_log = 0;
            unhook();
            syscall_close(fd);
            OBS("W4", "%s write of 4 sectors, error before %d: %x, error %x, events %04x, calls %d %d %d %d %d", failed == 5 ? "asynchronous" : "synchronous", failed, r, error, came, CALLS);
            int waiting = failed == 5;
            CHECK(waiting ? 0 : failed == 4 ? -1 : 0x200, r);
            if (waiting) CHECK(0x0100, came & 0xff00);
            for (int i = 0; i < 6; i++) CHECK(i < 4 ? 20 + i : 10 + i, what(port, 64 + i));
            if (failed == 0 || waiting) {
                // The sector before is not of this call. The retail kernel
                // writes what is in memory before the buffer, all the same.
                CHECK(isOpenBiosPresent() ? -1 : 63, standsFor(port, 0));
            } else if (failed == 4) {
                CHECK(-1, standsFor(port, 0));
                CHECK(1, s_calls[1]);
            } else {
                CHECK(64 + failed - 1, standsFor(port, 0));
                CHECK(20 + failed - 1, what(port, 36));
                // OpenBIOS asks the card three more times: after the sector that
                // reported the error, the spare one and its entry.
                CHECK(isOpenBiosPresent() ? 9 : 6, s_calls[0]);
                CHECK(1, s_calls[4]);
            }
            CHECK(-1, standsFor(port, 1));
        }
        CU(format)(slot ? "bu10:" : "bu00:");
    }
    closeCardEvents();
    syscall_closeEvent(s_writeFailed);
    CU(stopCard)();
)

CESTER_BODY(
    // A card with bad sectors: a write to one leaves it as it was, and the card
    // says so with the command after it. The emulator's card takes the write in
    // an unused sector instead.
    #define UNUSED_SECTOR 0x3e
    static const int16_t *s_bad;
    static int s_lastWasBad;
    static int s_inTheBackground;
    static volatile int s_flagWanted;
    static void flagLastWrite(void) {
        if (!s_lastWasBad) return;
        // Not from within an interrupt: whoever waits for the end does it.
        if (s_inTheBackground) s_flagWanted = 1;
        else failLastWrite(s_slot);
    }
    static int isBad(int sector) {
        for (int i = 0; s_bad[i]; i++) {
            // ALL_SPARES
            if (s_bad[i] == sector || (s_bad[i] == -1 && sector >= 36 && sector < 56)) return 1;
        }
        return 0;
    }
    static int badCardWrite(int port, int sector, const uint8_t *buffer) {
        flagLastWrite();
        s_lastWasBad = isBad(sector);
        s_writes++;
        return ((int (*)(int, int, const uint8_t *))s_cardWrite)(port, s_lastWasBad ? UNUSED_SECTOR : sector, buffer);
    }
    static int badCardInfo(int port) {
        flagLastWrite();
        return ((int (*)(int))s_cardInfo)(port);
    }
    static uint32_t settleBad(void) {
        uint32_t came = 0;
        uint32_t start = lines();
        while (since(start) < 50000 && !(came & 0xff00)) {
            came |= poll();
            if (s_flagWanted) {
                s_flagWanted = 0;
                pcsx_execSlot(s_slot + 1);
            }
        }
        return came & 0xff00;
    }

    #define ALL_SPARES -1
    // Four sectors go to the first block of the file, which is sector 64 on.
    // Then maybe four more, and again, with other sectors bad.
    static const struct {
        const char *what;
        int16_t bad[3][5];
        int fails;  // a bit for each time
    } s_cases[] = {
        {"one sector", {{65}}, 0},
        {"two in a row", {{64, 65}}, 0},
        {"three in a row", {{64, 65, 66}}, 0},
        {"the last two", {{66, 67}}, 0},
        {"a sector and a spare", {{64, 36}}, 0},
        {"a sector and three spares", {{65, 36, 37, 38}}, 0},
        {"a sector and the entry of a spare", {{64, 16}}, 0},
        {"two in a row, a spare and an entry", {{65, 66, 36, 17}}, 0},
        {"a sector, then its replacement", {{64}, {64, 36}}, 0},
        {"a sector, then its replacement and the next", {{64}, {64, 65, 36}}, 0},
        {"a spare and its entry, which work again", {{64, 36, 16}, {64}}, 0},
        // The old entry cannot be retired, and is found first.
        {"a sector, then its replacement and the entry", {{64}, {64, 36, 16}}, 2},
        // Two entries name the sector after the second time.
        {"the same, and then the entry works again", {{64}, {64, 36, 16}, {64, 36}}, 2},
        {"a sector and all spares", {{64, ALL_SPARES}}, 1},
    };
)

// What a write says has to be true after the directory of the card is read
// again, as it is when the console starts. The retail kernel loses data here:
// it takes the second error for one of the spare sector.
CESTER_TEST(bad_sectors, ti,
    CU(startCard)();
    openCardEvents();
    volatile uint32_t *entry = (volatile uint32_t *)CU(getB0Table)() + 0x4e;
    // In slot 1 the program waits, in slot 2 it does not.
    for (int slot = 0; slot < 2; slot++) {
        int port = slot << 4;
        const char *name = slot ? "bu10:BIMEMTEST-E" : "bu00:BIMEMTEST-E";
        s_slot = slot;
        s_inTheBackground = slot;
        for (int number = 0; number < sizeof(s_cases) / sizeof(s_cases[0]); number++) {
            CU(format)(slot ? "bu10:" : "bu00:");
            syscall_close(syscall_open(name, PSXF_CREAT | (1 << 16)));
            int seed = 0;
            // A program tries again when a write fails.
            int last = s_cases[number].bad[2][0] ? 2 : s_cases[number].bad[1][0] ? 1 : 0;
            for (int round = 0; round < last + 2; round++) {
                int step = round > last ? last : round;
                s_bad = s_cases[number].bad[step];
                seed = 100 + number * 16 + round * 4;
                for (int i = 0; i < 4; i++) fill(s_big + i * 128, seed + i);
                int fd = syscall_open(name, PSXF_WRITE | (slot ? PSXF_ASYNC : 0));
                s_lastWasBad = 0;
                s_flagWanted = 0;
                s_writes = 0;
                poll();
                entry[0] = (uint32_t)badCardWrite;
                entry[-1] = (uint32_t)badCardInfo;
                int r = syscall_write(fd, s_big, 4 * 128);
                uint32_t came = slot ? settleBad() : 0;
                entry[0] = s_cardWrite;
                entry[-1] = s_cardInfo;
                syscall_close(fd);
                int worked = slot ? came == 0x0100 : r == 0x200;
                OBS("W8", "%s, slot %d, round %d: write %x, events %04x, %d writes", s_cases[number].what, slot + 1, round, r, came, s_writes);
                if (isOpenBiosPresent()) CHECK(!((s_cases[number].fails >> step) & 1), worked);
                if (!worked) continue;
                poll();
                CU(cardLoad)(port);
                uint32_t loaded = settle(50000, 0xff00) & 0xff00;
                fd = syscall_open(name, PSXF_READ);
                clearBig();
                int n = syscall_read(fd, s_big, 4 * 128);
                syscall_close(fd);
                int good = 0;
                for (int i = 0; i < 4; i++) good |= holds(s_big + i * 128, seed + i) << i;
                OBS("W8", "  load %04x, read %x, the data back %x", loaded, n, good);
                CHECK(0x0100, loaded);
                CHECK(0x200, n);
                if (isOpenBiosPresent()) CHECK(15, good);
                if (round == last) break;
            }
        }
        CU(format)(slot ? "bu10:" : "bu00:");
    }
    closeCardEvents();
    CU(stopCard)();
)

CESTER_BODY(
    // Two cards with bad sectors. The transfer in the background slot goes on
    // while the program waits for something in the other one.
    #define LONG_SECTORS 48
    static uint8_t s_long[LONG_SECTORS * 128];
    static int s_background;
    static const int16_t *s_badIn[2];
    static volatile int s_wasBadIn[2];
    static void flagIn(int slot) {
        if (!s_wasBadIn[slot]) return;
        s_wasBadIn[slot] = 0;
        s_flagWanted = 1;
        // In the background this is the end of the bad write, with its slot's
        // next turn two frames later.
        if (slot == s_background) pcsx_execSlot(slot + 1);
        else failLastWrite(slot);
    }
    static int bothCardWrite(int port, int sector, const uint8_t *buffer) {
        int slot = port >> 4;
        flagIn(slot);
        s_bad = s_badIn[slot];
        int bad = s_wasBadIn[slot] = isBad(sector);
        return ((int (*)(int, int, const uint8_t *))s_cardWrite)(port, bad ? UNUSED_SECTOR : sector, buffer);
    }
    static int bothCardInfo(int port) {
        flagIn(port >> 4);
        return ((int (*)(int))s_cardInfo)(port);
    }
    static uint32_t settleBackground(void) {
        uint32_t came = 0;
        uint32_t start = lines();
        while (since(start) < 60000 && !(came & 0xff00)) {
            came |= poll();
        }
        return came & 0xff00;
    }
    static const char *const s_names[2] = {"bu00:BIMEMTEST-E", "bu10:BIMEMTEST-E"};
    static const char *const s_others[2] = {"bu00:BIMEMTEST-F", "bu10:BIMEMTEST-F"};
    static const char *const s_thirds[2] = {"bu00:BIMEMTEST-G", "bu10:BIMEMTEST-G"};
    static void startBoth(void) {
        volatile uint32_t *entry = (volatile uint32_t *)CU(getB0Table)() + 0x4e;
        s_cardWrite = entry[0];
        s_cardInfo = entry[-1];
        s_flagWanted = 0;
        s_wasBadIn[0] = s_wasBadIn[1] = 0;
        entry[0] = (uint32_t)bothCardWrite;
        entry[-1] = (uint32_t)bothCardInfo;
    }
    static void endBoth(void) {
        volatile uint32_t *entry = (volatile uint32_t *)CU(getB0Table)() + 0x4e;
        entry[0] = s_cardWrite;
        entry[-1] = s_cardInfo;
    }
    static int startLong(int fd, uint32_t seed) {
        for (int i = 0; i < LONG_SECTORS; i++) fill(s_long + i * 128, seed + i);
        poll();
        return syscall_write(fd, s_long, sizeof(s_long));
    }
    // How many sectors of the file hold what was written, after the card's
    // directory was read again.
    static int goodSectors(int slot, uint32_t seed, int count) {
        poll();
        CU(cardLoad)(slot << 4);
        settle(50000, 0xff00);
        int fd = syscall_open(s_names[slot], PSXF_READ);
        int good = 0;
        for (int i = 0; i < count; i++) {
            if (syscall_read(fd, s_frame, 128) != 128) break;
            good += holds(s_frame, seed + i);
        }
        syscall_close(fd);
        return good;
    }

    static const struct {
        const char *what;
        int count;
        int16_t bad[5];
        int fails;
    } s_bothCases[] = {
        {"one sector", 1, {0}, 0},
        {"one bad sector", 1, {64}, 1},
        {"four sectors, the second one bad", 4, {65}, 0},
        {"four sectors, two of them and a spare bad", 4, {64, 65, 36}, 0},
    };
    static const int16_t s_noneBad[1] = {0};
    static const int16_t s_lastBad[2] = {71, 0};
    static const int16_t s_longBad[4] = {66, 71, 37, 0};
)

// The program waits for a transfer in one slot while the other slot has its own
// in the background. How each ends is up to its own card. The retail kernel
// takes the end of one for that of the other: it reports a failed write as good,
// and good ones as failed.
CESTER_TEST(both_slots, ti,
    CU(startCard)();
    openCardEvents();
    int openBios = isOpenBiosPresent();
    for (int slot = 0; slot < 2; slot++) {
        s_background = 1 - slot;
        for (int number = 0; number < sizeof(s_bothCases) / sizeof(s_bothCases[0]); number++) {
            // The slots take turns, a frame each. A step is a quarter of both.
            for (int turn = 0; turn < 4; turn += s_bothCases[number].count == 1 ? 1 : 2) {
                for (int i = 0; i < 2; i++) {
                    CU(format)(i ? "bu10:" : "bu00:");
                    syscall_close(syscall_open(s_names[i], PSXF_CREAT | (1 << 16)));
                }
                int count = s_bothCases[number].count;
                uint32_t seed = 1000 + number * 256 + turn * 64;
                for (int i = 0; i < 4; i++) fill(s_big + i * 128, seed + i);
                int fd = syscall_open(s_names[slot], PSXF_WRITE);
                int other = syscall_open(s_names[s_background], PSXF_WRITE | PSXF_ASYNC);
                s_badIn[slot] = s_bothCases[number].bad;
                s_badIn[s_background] = s_longBad;
                startBoth();
                int q = startLong(other, seed + 8);
                waitLines(600 + turn * 131);
                int r = syscall_write(fd, s_big, count * 128);
                uint32_t came = settleBackground();
                endBoth();
                syscall_close(other);
                syscall_close(fd);
                int good = goodSectors(slot, seed, count);
                int goodOther = goodSectors(s_background, seed + 8, LONG_SECTORS);
                OBS("W9", "slot %d, %s, turn %d: write %x, %d good; background %x, events %04x, %d good", slot + 1, s_bothCases[number].what, turn, r, good, q, came, goodOther);
                if (!openBios) continue;
                CHECK(s_bothCases[number].fails ? -1 : count * 128, r);
                if (r == count * 128) CHECK(count, good);
                CHECK(0x0100, came);
                CHECK(LONG_SECTORS, goodOther);
            }
        }
        // The other calls that wait.
        for (int turn = 0; turn < 4; turn += 2) {
            for (int i = 0; i < 2; i++) {
                CU(format)(i ? "bu10:" : "bu00:");
                syscall_close(syscall_open(s_names[i], PSXF_CREAT | (1 << 16)));
            }
            uint32_t seed = 3000 + turn * 64;
            for (int i = 0; i < 4; i++) fill(s_big + i * 128, seed + i);
            int fd = syscall_open(s_names[slot], PSXF_READ | PSXF_WRITE);
            syscall_write(fd, s_big, 4 * 128);
            CU(lseek)(fd, 0, 0);
            clearBig();
            int other = syscall_open(s_names[s_background], PSXF_WRITE | PSXF_ASYNC);
            s_badIn[slot] = s_badIn[s_background] = s_noneBad;
            startLong(other, seed + 8);
            waitLines(600 + turn * 131);
            int n = syscall_read(fd, s_big, 4 * 128);
            int good = 0;
            for (int i = 0; i < 4; i++) good += holds(s_big + i * 128, seed + i);
            syscall_close(fd);
            fd = syscall_open(s_others[slot], PSXF_CREAT | (1 << 16));
            int createError = fd < 0 ? CU(getErrno)() : 0;
            if (fd >= 0) syscall_close(fd);
            int renamed = CU(rename)(s_others[slot], s_thirds[slot]);
            int erased = CU(erase)(s_thirds[slot]);
            uint32_t came = settleBackground();
            syscall_close(other);
            int goodOther = goodSectors(s_background, seed + 8, LONG_SECTORS);
            OBS("W10", "slot %d, turn %d: read %x, %d good, create error %x, rename %d, erase %d; background events %04x, %d good", slot + 1, turn, n, good, createError, renamed, erased, came, goodOther);
            if (!openBios) continue;
            CHECK(4 * 128, n);
            CHECK(4, good);
            CHECK(0, createError);
            CHECK(1, renamed);
            CHECK(1, erased);
            CHECK(0x0100, came);
            CHECK(LONG_SECTORS, goodOther);
        }
        // To let a new card through in one slot does not hide an error in the
        // other. The background's error is there when its next turn starts.
        for (int turn = 0; turn < 4; turn += 2) {
            CU(format)(s_background ? "bu10:" : "bu00:");
            syscall_close(syscall_open(s_names[s_background], PSXF_CREAT | (1 << 16)));
            int other = syscall_open(s_names[s_background], PSXF_WRITE | PSXF_ASYNC);
            s_badIn[slot] = s_noneBad;
            s_badIn[s_background] = s_longBad;
            startBoth();
            startLong(other, 5000 + turn * 64);
            uint32_t start = lines();
            while (!s_flagWanted && since(start) < 10000) __asm__ volatile("" : : : "memory");
            waitLines(turn * 131);
            int r = CU(cardWriteTest)(slot << 4);
            // Its events are the same ones.
            uint32_t first = settleBackground();
            uint32_t came = settleBackground();
            endBoth();
            syscall_close(other);
            int good = goodSectors(s_background, 5000 + turn * 64, LONG_SECTORS);
            OBS("W11", "slot %d, turn %d: write test %d, events %04x; background events %04x, %d good", slot + 1, turn, r, first, came, good);
            if (!openBios) continue;
            CHECK(0x0100, first);
            CHECK(0x0100, came);
            CHECK(LONG_SECTORS, good);
        }
        // To let a new card through ends with the transfer in the other slot,
        // so the kernel tells when the card has been out since.
        {
            int port = slot << 4;
            CU(cardWriteTest)(port);
            settleBackground();
            int other = syscall_open(s_names[s_background], PSXF_WRITE | PSXF_ASYNC);
            startLong(other, 6000);
            waitLines(1000);
            syscall_mcAllowNewCard();
            uint32_t came = settleBackground();
            syscall_close(other);
            pcsx_execSlot(slot + 3);
            waitLines(1000);
            // The emulator's card is a new one after a select without it.
            uint8_t in;
            int critical = enterCriticalSection();
            SIOS[0].ctrl = SIO_CTRL_TXEN | SIO_CTRL_DTR | (slot ? SIO_CTRL_PORTSEL : 0);
            cardDelay(300);
            cardByte(0x81, &in);
            SIOS[0].ctrl = 0;
            if (critical) leaveCriticalSection();
            pcsx_execSlot(slot + 3);
            waitLines(1000);
            poll();
            CU(cardInfo)(port);
            uint32_t info = settleBackground();
            OBS("W14", "slot %d: background events %04x, card changed, _card_info events %04x", slot + 1, came, info);
            CHECK(0x0100, came);
            CHECK(0x0800, info);
            CU(cardWriteTest)(port);
            settleBackground();
        }
        // A failure in the background reaches the program, whatever it waits for
        // in the other slot. The retail kernel takes the event back. Seen once,
        // it does not come again, and that of a call that waits never does.
        for (int turn = 0; turn < 2; turn++) {
            for (int i = 0; i < 2; i++) {
                CU(format)(i ? "bu10:" : "bu00:");
                syscall_close(syscall_open(s_names[i], PSXF_CREAT | (1 << 16)));
            }
            int fd = syscall_open(s_names[slot], PSXF_WRITE);
            int other = syscall_open(s_names[s_background], PSXF_WRITE | PSXF_ASYNC);
            s_badIn[slot] = s_noneBad;
            s_badIn[s_background] = s_lastBad;
            startBoth();
            poll();
            syscall_write(other, s_big, 8 * 128);
            waitLines(600 + turn * 262);
            int r = syscall_write(fd, s_long, sizeof(s_long));
            syscall_close(fd);
            uint32_t came = poll() & 0xff00;
            fd = syscall_open(s_names[slot], PSXF_WRITE);
            s_badIn[slot] = s_lastBad;
            int second = syscall_write(fd, s_big, 8 * 128);
            uint32_t after = poll() & 0xff00;
            endBoth();
            syscall_close(fd);
            syscall_close(other);
            OBS("W15", "slot %d, turn %d: write %x, background events %04x; a write that fails %x, events %04x", slot + 1, turn, r, came, second, after);
            if (openBios) CHECK(sizeof(s_long), r);
            if (openBios) CHECK(0x0200, came);
            CHECK(-1, second);
            CHECK(0, after);
        }
        // A command for one slot, at any time of a transfer in the other one.
        int ended = 0;
        for (int turn = 0; turn < 24; turn++) {
            int other = syscall_open(s_names[s_background], PSXF_WRITE | PSXF_ASYNC);
            startLong(other, 7000);
            waitLines(526 + turn * 22);
            syscall_mcReadSector(slot << 4, 0, s_frame);
            ended += settleBackground() == 0x0100;
            syscall_close(other);
        }
        OBS("W12", "slot %d: %d of 24 background transfers ended well", slot + 1, ended);
        if (openBios) CHECK(24, ended);
        CU(format)("bu00:");
        CU(format)("bu10:");
    }
    closeCardEvents();
    CU(stopCard)();
)

// A write whose last sector failed leaves the card saying so. A program that
// then makes, renames or erases a file has nothing to do with that. The retail
// kernel refuses, after it freed the second block of the file to erase, and it
// can hang when it is to make a file.
CESTER_TEST(after_an_error, ti,
    CU(startCard)();
    openCardEvents();
    int openBios = isOpenBiosPresent();
    static const struct {
        const char *what;
        uint8_t states[5];
    } calls[] = {
        {"rename", {0x51, 0x51, 0x53, 0xa0, 0xa0}},
        {"erase", {0xa1, 0x51, 0x53, 0xa0, 0xa0}},
        {"erase of two blocks", {0x51, 0xa1, 0xa3, 0xa0, 0xa0}},
        {"create", {0x51, 0x51, 0x53, 0x51, 0xa0}},
        {"create of two blocks", {0x51, 0x51, 0x53, 0x51, 0x53}},
    };
    for (int slot = 0; slot < 2; slot++) {
        for (int call = 0; call < (openBios ? 5 : 3); call++) {
            CU(format)(slot ? "bu10:" : "bu00:");
            syscall_close(syscall_open(s_names[slot], PSXF_CREAT | (1 << 16)));
            syscall_close(syscall_open(s_others[slot], PSXF_CREAT | (2 << 16)));
            failLastWrite(slot);
            int worked;
            if (call >= 3) {
                int fd = syscall_open(s_thirds[slot], PSXF_CREAT | ((call - 2) << 16));
                worked = fd >= 0;
                if (worked) syscall_close(fd);
            } else if (call == 0) {
                worked = CU(rename)(s_names[slot], s_thirds[slot]);
            } else {
                worked = CU(erase)(call == 1 ? s_names[slot] : s_others[slot]);
            }
            int error = worked ? 0 : CU(getErrno)();
            OBS("W13", "slot %d, %s: %d, error %x", slot + 1, calls[call].what, worked, error);
            if (openBios) CHECK(1, worked);
            for (int i = 0; i < 5; i++) {
                sectorRead(slot << 4, i + 1, s_frame);
                LOG("OBS   entry %d: %02x, %s\n", i + 1, s_frame[0], s_frame + 10);
                if (openBios) CHECK(calls[call].states[i], s_frame[0]);
                if (openBios && call == 0 && i == 0) CHECK('G', s_frame[20]);
            }
        }
        CU(format)(slot ? "bu10:" : "bu00:");
    }
    closeCardEvents();
    CU(stopCard)();
)
