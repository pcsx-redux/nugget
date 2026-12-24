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

#include "../memcard-files/card-util.h"
#include "common/hardware/hwregs.h"
#include "common/hardware/pcsxhw.h"
#include "common/kernel/openbios.h"
#include "common/psxlibc/stdio.h"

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
