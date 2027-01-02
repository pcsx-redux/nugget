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

// What the kernel's "bu" device does at the edges: a transfer that runs past
// the end of the file, lengths that are not whole sectors, and the file
// position after an asynchronous transfer. Also how long the events of the
// single sector calls last. The card is the one in MEMCARD_PORT (0 = slot 1,
// 1 = slot 2) and the other slot is never addressed.
//
// THIS TEST WRITES TO THE CARD. It is for test cards, but it never calls format
// and it leaves other saves alone: its file goes to a free block, and every
// sector that changes is read first and put back at the end. It refuses a
// PocketStation, and a card that has replaced a broken sector, because sector
// 24h then holds part of a save. A run that is cut short leaves the file
// behind, and the next run takes it out. What the free block and sector 24h
// held before, like a deleted save, is lost then, and a blank card may be left
// with a directory.
//
// The expected values are those of the SCPH-5501's kernel.

#include <stdint.h>

#include "common/hardware/hwregs.h"
#include "common/kernel/openbios.h"
#include "common/psxlibc/stdio.h"
#include "tests/bios/memcard-files/card-util.h"

#ifndef MEMCARD_PORT
#define MEMCARD_PORT 0
#endif

#define PORT (MEMCARD_PORT << 4)
#define FILE_NAME (MEMCARD_PORT == 0 ? "bu00:BIMEMTEST-FILES" : "bu10:BIMEMTEST-FILES")

// For what never returns, or destroys the card, on the retail kernel.
#ifdef PCSX_TESTS
#define CESTER_OPENBIOS_TEST CESTER_TEST
#else
#define CESTER_OPENBIOS_TEST CESTER_SKIP_TEST
#endif

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
    // Block 0, and the one block the file gets.
    static uint8_t s_block0[64][128];
    static uint8_t s_fileBlock[64][128];
    static uint8_t s_frame[128];
    static uint8_t s_buffer[0x400];
    static int s_ready = 0;
    static int s_saved = 0;
    static int s_first = 0;

    static void fill(uint8_t *buf, uint32_t len, uint32_t seed) {
        uint32_t x = seed * 2654435761u + 7;
        for (uint32_t i = 0; i < len; i++) {
            x = x * 1103515245u + 12345u;
            buf[i] = (uint8_t)(x >> 16);
        }
    }

    static int same(const uint8_t *a, const uint8_t *b, uint32_t len) {
        for (uint32_t i = 0; i < len; i++) {
            if (a[i] != b[i]) return 0;
        }
        return 1;
    }

    static int holds(const uint8_t *buf, uint32_t seed) {
        uint8_t expected[128];
        fill(expected, 128, seed);
        return same(buf, expected, 128);
    }

    static int put(int sector, uint32_t seed) {
        fill(s_frame, 128, seed);
        return sectorWrite(PORT, sector, s_frame) == DONE;
    }

    static int sectorHolds(int sector, uint32_t seed) {
        return sectorRead(PORT, sector, s_frame) == DONE && holds(s_frame, seed);
    }

    static void clearBuffer(void) {
        for (uint32_t i = 0; i < sizeof(s_buffer); i++) s_buffer[i] = 0xaa;
    }

    static int isAll(const uint8_t *buf, uint32_t len, uint8_t value) {
        for (uint32_t i = 0; i < len; i++) {
            if (buf[i] != value) return 0;
        }
        return 1;
    }

    // A frame of the directory a formatted card has.
    static void emptyFrame(int s) {
        for (int i = 0; i < 128; i++) s_frame[i] = 0;
        if (s == 0) {
            s_frame[0] = 'M';
            s_frame[1] = 'C';
        } else if (s < 16) {
            s_frame[0] = 0xa0;
            s_frame[8] = s_frame[9] = 0xff;
        } else {
            for (int i = 0; i < 4; i++) s_frame[i] = 0xff;
            s_frame[8] = s_frame[9] = 0xff;
        }
        uint8_t x = 0;
        for (int i = 0; i < 127; i++) x ^= s_frame[i];
        s_frame[127] = x;
    }

    // A blank card gets that directory. Frame 0 is the last one, so a run that
    // is cut short in here leaves a card that still counts as blank.
    static int writeEmptyDirectory(void) {
        for (int s = 35; s >= 0; s--) {
            emptyFrame(s);
            if (sectorWrite(PORT, s, s_frame) != DONE) return 0;
        }
        return 1;
    }

    // Frame 0 alone could be the one lost sector of a card full of saves.
    static int isBlank(void) {
        for (int s = 0; s < 36; s++) {
            if (isAll(s_block0[s], 128, 0) || isAll(s_block0[s], 128, 0xff)) continue;
            emptyFrame(s);
            if (s == 0 || !same(s_block0[s], s_frame, 128)) return 0;
        }
        return 1;
    }

    static int hasReplacedSectors(void) {
        for (int s = 16; s < 36; s++) {
            if (!isAll(s_block0[s], 4, 0xff)) return 1;
        }
        return 0;
    }

    static int putBack(int sector, const uint8_t *old) {
        for (int i = 0; i < 5; i++) {
            if (sectorWrite(PORT, sector, old) != DONE) continue;
            if (sectorRead(PORT, sector, s_frame) == DONE && same(s_frame, old, 128)) return 1;
        }
        return 0;
    }

    // Scanlines, counted by timer 1.
    static uint32_t lines(void) { return COUNTERS[1].value & 0xffff; }
    static void waitLines(uint32_t count) {
        uint32_t start = lines();
        for (uint32_t spin = 0; spin < 0x400000 && ((lines() - start) & 0xffff) < count; spin++) asm volatile("");
    }

    static int position(int fd) { return CU(lseek)(fd, 0, 1); }

    // Stands in for the kernel's sector write, and refuses one of the calls.
    static int (*s_realWrite)(int, int, uint8_t *);
    static int s_refused = -1;
    static int refusingWrite(int port, int sector, uint8_t *buffer) {
        return s_refused-- == 0 ? 0 : s_realWrite(port, sector, buffer);
    }
)

CESTER_TEST(prepare_the_card, ti,
    int kind = whatIsInSlot(MEMCARD_PORT);
    LOG("MCF port %d, slot %d: %s\n", PORT, MEMCARD_PORT + 1, kind == SLOT_EMPTY ? "empty" : kind == SLOT_CARD ? "a card" : "a PocketStation, REFUSED");
    cester_assert_int_eq(SLOT_CARD, kind);
    CU(initCard)(0);
    CU(startCard)();
    CU(cardAuto)(0);
    openCardEvents();
    COUNTERS[1].mode = 0x100;
    // Without the block read, nothing below writes.
    int bad = kind == SLOT_CARD ? 0 : 64;
    for (int s = 0; s < 64 && kind == SLOT_CARD; s++) {
        if (sectorRead(PORT, s, s_block0[s]) != DONE) bad++;
    }
    LOG("  block 0 read, %d sectors failed, frame 0 starts %02x %02x\n", bad, s_block0[0][0], s_block0[0][1]);
    cester_assert_int_eq(0, bad);
    int usable = 0;
    if (!bad) {
        if (isBlank()) {
            LOG("  blank card\n");
            usable = 1;
            s_first = 1;
        } else if (s_block0[0][0] == 'M' && s_block0[0][1] == 'C' && !hasReplacedSectors()) {
            usable = 1;
            // The kernel takes the lowest free block. Only the first seven are
            // looked at.
            for (int b = 7; b >= 1; b--) {
                uint8_t *d = s_block0[b];
                if (d[0] == 0x51 && same(d + 10, (const uint8_t *)"BIMEMTEST-FILES", 16)) {
                    LOG("  block %d: left by a run that was cut short\n", b);
                    d[0] = 0xa1;
                    d[127] ^= 0x51 ^ 0xa1;
                }
                LOG("  block %d: %02x\n", b, d[0]);
                if ((d[0] & 0xf0) == 0xa0) s_first = b;
            }
        }
    }
    if (!usable || !s_first) LOG("  REFUSED: neither blank nor formatted, a replaced sector, or no free block\n");
    cester_assert_int_eq(1, usable);
    cester_assert_int_gt(s_first, 0);
    if (usable && s_first) {
        bad = 0;
        for (int s = 0; s < 64; s++) {
            if (sectorRead(PORT, s_first * 64 + s, s_fileBlock[s]) != DONE) bad++;
        }
        cester_assert_int_eq(0, bad);
        if (!bad) {
            s_saved = s_ready = 1;
            // The asserts evaluate their arguments more than once, so writes
            // stay out of them.
            if (s_block0[0][0] != 'M') s_ready = writeEmptyDirectory();
            cester_assert_int_eq(1, s_ready);
        }
    }
    if (s_ready) {
        // A write is what ends the card's new state, and the directory load
        // needs that. The sector keeps its contents.
        for (int i = 0; i < 128; i++) s_frame[i] = 0xff;
        int woken = sectorWrite(PORT, 0x24, s_block0[0][0] == 'M' ? s_block0[0x24] : s_frame);
        cester_assert_int_eq(DONE, woken);
        drain(s_bu);
        int started = CU(cardLoad)(PORT);
        int e = waitFor(s_bu);
        // Without the card's directory in the kernel, no file calls.
        int fd = -1;
        if (woken == DONE && e == DONE) {
            CU(erase)(FILE_NAME);
            fd = syscall_open(FILE_NAME, PSXF_CREAT | (1 << 16));
        }
        LOG("  _card_load %d, event %d, create %d\n", started, e, fd);
        if (fd >= 0) syscall_close(fd);
        cester_assert_int_eq(DONE, e);
        cester_assert_int_ge(fd, 0);
        int entry = sectorRead(PORT, s_first, s_frame) == DONE ? s_frame[0] : -1;
        LOG("  file block %d, directory entry %02x\n", s_first, entry);
        cester_assert_int_eq(0x51, entry);
        int named = same(s_frame + 10, (const uint8_t *)"BIMEMTEST-FILES", 16);
        cester_assert_int_eq(1, named);
        if (entry != 0x51 || !named) s_ready = 0;
    }
    if (s_ready) {
        int ok = 1;
        for (int s = 0; s < 4; s++) ok = ok && put(s_first * 64 + s, 100 + s);
        ok = ok && put(s_first * 64 + 63, 163);
        ok = ok && put(0x24, 200);
        cester_assert_int_eq(1, ok);
        s_ready = ok;
    }
)

// The control for the cases below: inside the file, two sectors are the two
// that follow each other, and the position moves by the length.
CESTER_TEST(read_inside_the_file, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        clearBuffer();
        int fd = syscall_open(FILE_NAME, PSXF_READ);
        CU(lseek)(fd, 0x80, 0);
        int n = syscall_read(fd, s_buffer, 0x100);
        int pos = position(fd);
        syscall_close(fd);
        LOG("MCF read 100h at 80h: fd=%d returned %x, position %x, data %d %d\n", fd, n, pos, holds(s_buffer, 101), holds(s_buffer + 0x80, 102));
        cester_assert_int_eq(0x100, n);
        cester_assert_int_eq(0x180, pos);
        cester_assert_int_eq(1, holds(s_buffer, 101));
        cester_assert_int_eq(1, holds(s_buffer + 0x80, 102));
    }
)

// Only the start of a transfer is checked against the file size. What lies past
// the end comes from sector 24h, the first spare sector for broken ones, and
// the call reports success.
CESTER_TEST(read_past_the_end, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        clearBuffer();
        int fd = syscall_open(FILE_NAME, PSXF_READ);
        CU(lseek)(fd, 0x1f80, 0);
        int n = syscall_read(fd, s_buffer, 0x100);
        int pos = position(fd);
        int next = syscall_read(fd, s_buffer + 0x200, 0x80);
        syscall_close(fd);
        LOG("MCF read 100h at 1F80h of 2000h: returned %x, position %x, data %d, sector 24h %d, a read from there %x\n", n, pos, holds(s_buffer, 163), holds(s_buffer + 0x80, 200), next);
        cester_assert_int_eq(0x100, n);
        cester_assert_int_eq(0x2080, pos);
        cester_assert_int_eq(1, holds(s_buffer, 163));
        cester_assert_int_eq(1, holds(s_buffer + 0x80, 200));
        cester_assert_int_eq(-1, next);
    }
)

// Of more sectors than one past the end, only the first comes from sector 24h.
// The retail kernel goes on with sectors 0, 1, 2 and so on: the header of the
// card and the directory. OpenBIOS reads no more.
CESTER_TEST(read_far_past_the_end, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        int filled = put(s_first * 64 + 62, 162);
        cester_assert_int_eq(1, filled);
        clearBuffer();
        int fd = syscall_open(FILE_NAME, PSXF_READ);
        CU(lseek)(fd, 0x1f00, 0);
        int n = syscall_read(fd, s_buffer, 0x300);
        int pos = position(fd);
        syscall_close(fd);
        int header = sectorRead(PORT, 0, s_frame) == DONE && same(s_buffer + 0x180, s_frame, 128);
        int untouched = isAll(s_buffer + 0x180, 0x180, 0xaa);
        LOG("MCF read 300h at 1F00h of 2000h: returned %x, position %x, data %d %d, sector 24h %d, then sector 0 %d, or nothing %d\n", n, pos, holds(s_buffer, 162), holds(s_buffer + 0x80, 163), holds(s_buffer + 0x100, 200), header, untouched);
        cester_assert_int_eq(0x300, n);
        cester_assert_int_eq(0x2200, pos);
        cester_assert_int_eq(1, holds(s_buffer, 162));
        cester_assert_int_eq(1, holds(s_buffer + 0x80, 163));
        cester_assert_int_eq(1, holds(s_buffer + 0x100, 200));
        int openBios = isOpenBiosPresent();
        cester_assert_int_eq(openBios, untouched);
        cester_assert_int_eq(!openBios, header);
    }
)

// A write like that would destroy the card on the retail kernel.
CESTER_OPENBIOS_TEST(write_far_past_the_end, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        static uint8_t before[3][128];
        int good = 1;
        for (int s = 0; s < 3; s++) good = good && sectorRead(PORT, s, before[s]) == DONE;
        good = good && put(0x24, 200);
        for (int i = 0; i < 6; i++) fill(s_buffer + i * 0x80, 0x80, 310 + i);
        int fd = syscall_open(FILE_NAME, PSXF_WRITE);
        CU(lseek)(fd, 0x1f00, 0);
        int n = syscall_write(fd, s_buffer, 0x300);
        int pos = position(fd);
        syscall_close(fd);
        int inside = sectorHolds(s_first * 64 + 62, 310) && sectorHolds(s_first * 64 + 63, 311);
        int spare = sectorHolds(0x24, 312);
        int kept = 0;
        for (int s = 0; s < 3; s++) kept += sectorRead(PORT, s, s_frame) == DONE && same(s_frame, before[s], 128);
        LOG("MCF write 300h at 1F00h of 2000h: returned %x, position %x, inside %d, sector 24h %d, sectors 0 to 2 kept %d\n", n, pos, inside, spare, kept);
        for (int s = 0; s < 3; s++) if (kept != 3) putBack(s, before[s]);
        good = good && put(s_first * 64 + 63, 163) && put(0x24, 200);
        cester_assert_int_eq(1, good);
        cester_assert_int_eq(0x300, n);
        cester_assert_int_eq(0x2200, pos);
        cester_assert_int_eq(1, inside);
        cester_assert_int_eq(1, spare);
        cester_assert_int_eq(3, kept);
    }
)

// A write of one sector past the end: the second half lands in sector 24h.
CESTER_TEST(write_past_the_end, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        fill(s_buffer, 0x80, 300);
        fill(s_buffer + 0x80, 0x80, 301);
        int before = sectorHolds(0x24, 200);
        int fd = syscall_open(FILE_NAME, PSXF_WRITE);
        CU(lseek)(fd, 0x1f80, 0);
        int n = syscall_write(fd, s_buffer, 0x100);
        int pos = position(fd);
        syscall_close(fd);
        int last = sectorHolds(s_first * 64 + 63, 300);
        int spare = sectorHolds(0x24, 301);
        LOG("MCF write 100h at 1F80h of 2000h: returned %x, position %x, last sector %d, sector 24h %d (was the old one %d)\n", n, pos, last, spare, before);
        cester_assert_int_eq(1, before);
        cester_assert_int_eq(0x100, n);
        cester_assert_int_eq(0x2080, pos);
        cester_assert_int_eq(1, last);
        cester_assert_int_eq(1, spare);
    }
)

// A length that is not whole sectors: the whole ones are read, the result is 0.
CESTER_TEST(read_part_of_a_sector, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        clearBuffer();
        int fd = syscall_open(FILE_NAME, PSXF_READ);
        int n40 = syscall_read(fd, s_buffer, 0x40);
        int untouched = isAll(s_buffer, sizeof(s_buffer), 0xaa);
        int pos40 = position(fd);
        int nc0 = syscall_read(fd, s_buffer, 0xc0);
        int posc0 = position(fd);
        syscall_close(fd);
        LOG("MCF read 40h: %x, position %x, buffer untouched %d. Read C0h: %x, position %x, data %d, rest untouched %d\n", n40, pos40, untouched, nc0, posc0, holds(s_buffer, 100), isAll(s_buffer + 0x80, 0x80, 0xaa));
        cester_assert_int_eq(0, n40);
        cester_assert_int_eq(0, pos40);
        cester_assert_int_eq(1, untouched);
        cester_assert_int_eq(0, nc0);
        cester_assert_int_eq(0x80, posc0);
        cester_assert_int_eq(1, holds(s_buffer, 100));
        cester_assert_int_eq(1, isAll(s_buffer + 0x80, 0x80, 0xaa));
    }
)

// An asynchronous read leaves the position one sector short, so the next read
// gets the last sector again. An asynchronous write does not.
CESTER_TEST(position_after_async_read, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        for (int count = 1; count <= 4; count++) {
            clearBuffer();
            int fd = syscall_open(FILE_NAME, PSXF_READ | PSXF_ASYNC);
            drain(s_bu);
            int n = syscall_read(fd, s_buffer, count * 0x80);
            int e = waitFor(s_bu);
            int pos = position(fd);
            int good = 0;
            for (int i = 0; i < count; i++) good += holds(s_buffer + i * 0x80, 100 + i);
            clearBuffer();
            drain(s_bu);
            int n2 = syscall_read(fd, s_buffer, 0x80);
            int e2 = waitFor(s_bu);
            int again = holds(s_buffer, 100 + count - 1);
            syscall_close(fd);
            LOG("MCF async read of %d: fd=%d returned %x, event %d, %d sectors good, position %x. Next read: %x, event %d, same sector %d\n", count, fd, n, e, good, pos, n2, e2, again);
            cester_assert_int_eq(0, n);
            cester_assert_int_eq(DONE, e);
            cester_assert_int_eq(count, good);
            cester_assert_int_eq((count - 1) * 0x80, pos);
            cester_assert_int_eq(DONE, e2);
            cester_assert_int_eq(1, again);
        }
    }
)

CESTER_TEST(position_after_async_write, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        for (int count = 1; count <= 3; count++) {
            for (int i = 0; i < count; i++) fill(s_buffer + i * 0x80, 0x80, 400 + count * 10 + i);
            int fd = syscall_open(FILE_NAME, PSXF_WRITE | PSXF_ASYNC);
            drain(s_bu);
            int n = syscall_write(fd, s_buffer, count * 0x80);
            int e = waitFor(s_bu);
            int pos = position(fd);
            syscall_close(fd);
            int good = 0;
            for (int i = 0; i < count; i++) good += sectorHolds(s_first * 64 + i, 400 + count * 10 + i);
            LOG("MCF async write of %d: fd=%d returned %x, event %d, %d sectors good, position %x\n", count, fd, n, e, good, pos);
            cester_assert_int_eq(0, n);
            cester_assert_int_eq(DONE, e);
            cester_assert_int_eq(count, good);
            cester_assert_int_eq(count * 0x80, pos);
        }
    }
)

// By its code, the kernel takes the F0000011h events back at every Vblank. The
// runs show that they are gone after more than a frame. The card status
// says when the read is over without touching the events, so what the wait does
// to the event is seen in the event alone. Read at once, or 40 scanlines later,
// the event is there; after 600, more than a frame, it is gone.
CESTER_TEST(sector_event_lasts_one_frame, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        int written = put(0x24, 500);
        cester_assert_int_eq(1, written);
        static const uint32_t waits[4] = {0, 40, 600, 0};
        for (int arm = 0; arm < 4; arm++) {
            clearBuffer();
            drain(s_hw);
            uint32_t t0 = lines();
            int started = syscall_mcReadSector(PORT, 0x24, s_buffer);
            int busy = CU(cardStatus)(MEMCARD_PORT);
            int second = syscall_mcReadSector(PORT, 0x24, s_buffer + 0x80);
            uint32_t spin = 0;
            while (CU(cardStatus)(MEMCARD_PORT) != 1 && spin < 0x100000) spin++;
            uint32_t t1 = lines();
            waitLines(waits[arm]);
            int hw = syscall_testEvent(s_hw[DONE]);
            int again = syscall_testEvent(s_hw[DONE]);
            LOG("MCF _card_read %d, status %02x, a second one %d, ready after %d lines; %d lines later F0000011h,4 = %d then %d, data %d\n", started, busy, second, (t1 - t0) & 0xffff, waits[arm], hw, again, holds(s_buffer, 500));
            cester_assert_int_eq(1, started);
            cester_assert_int_eq(2, busy);
            cester_assert_int_eq(0, second);
            cester_assert_int_eq(1, holds(s_buffer, 500));
            cester_assert_int_eq(waits[arm] < 600 ? 1 : 0, hw);
            cester_assert_int_eq(0, again);
        }
    }
)

// Creating a file writes its directory entries, the last ones first. If one of
// those writes fails, the call fails and the blocks are still free.
CESTER_OPENBIOS_TEST(create_with_a_failing_write, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_ready) {
        const char *name = MEMCARD_PORT == 0 ? "bu00:BIMEMTEST-THREE" : "bu10:BIMEMTEST-THREE";
        void **table = CU(getB0Table)();
        s_realWrite = table[0x4e];
        for (int refused = 0; refused < 3; refused++) {
            s_refused = refused;
            table[0x4e] = refusingWrite;
            int fd = syscall_open(name, PSXF_CREAT | (3 << 16));
            table[0x4e] = s_realWrite;
            int left = s_refused;
            // Some entries are on the card now, without the first one.
            drain(s_bu);
            CU(cardLoad)(PORT);
            int loaded = waitFor(s_bu);
            cester_assert_int_eq(DONE, loaded);
            int fd2 = syscall_open(name, PSXF_CREAT | (3 << 16));
            if (fd2 >= 0) syscall_close(fd2);
            int entries = 0;
            for (int s = 1; s < 16; s++) {
                if (sectorRead(PORT, s, s_frame) != DONE) continue;
                entries = entries * 4 + (s_frame[0] >> 4 == 5 ? s_frame[0] & 3 : 0);
            }
            int erased = CU(erase)(name);
            LOG("MCF create, write %d refused (%d): %d, again %d, entries %x, erase %d\n", refused, left, fd, fd2, entries, erased);
            cester_assert_int_eq(-1, left);
            cester_assert_int_eq(-1, fd);
            cester_assert_int_ge(fd2, 0);
            // Two bits for each block: the file from above, then this one.
            cester_assert_int_eq(0x5b << 22, entries);
            cester_assert_int_eq(1, erased);
        }
    }
)

CESTER_TEST(put_the_card_back, ti,
    cester_assert_int_eq(1, s_ready);
    if (s_saved) {
        int erased = CU(erase)(FILE_NAME);
        int bad = 0;
        int changed = 0;
        for (int s = 0; s < 128; s++) {
            int sector = s < 64 ? s : s_first * 64 + s - 64;
            uint8_t *old = s < 64 ? s_block0[s] : s_fileBlock[s - 64];
            if (sectorRead(PORT, sector, s_frame) == DONE && same(s_frame, old, 128)) continue;
            changed++;
            if (!putBack(sector, old)) bad++;
        }
        LOG("MCF erase %d, %d sectors put back, %d failed\n", erased, changed, bad);
        cester_assert_int_eq(1, erased);
        cester_assert_int_eq(0, bad);
    }
    closeCardEvents();
    CU(stopCard)();
)
