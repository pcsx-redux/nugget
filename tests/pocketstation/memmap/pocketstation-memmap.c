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

// PocketStation memory map and I/O registers, read from the PS1 side over the
// memory card link (see pocketstation-link.h). Needs a PocketStation in a card
// slot. Every address is read three times and has to give the same value each
// time. Values that belong to one unit or to its current state are printed,
// and compared with each other; only what the hardware fixes is asserted as a
// number.
//
// This build only reads. Two builds write, for a unit whose owner agrees:
// POCKETSTATION_TIMER=true writes the registers of timer 2, if it is stopped
// with its interrupt masked, and restores them. POCKETSTATION_WRITES=true
// writes a pattern to kernel RAM 0F4h and into the ranges without registers.
// Neither addresses flash memory. If power or link fail in between, the
// timer registers or the RAM word stay changed.

#include <stdint.h>

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#include "common/syscalls/syscalls.h"
#include "pocketstation-link.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
    struct Range {
        uint32_t addr;
        int len;
    };

    // Ranges without a register that read as zero.
    static const struct Range s_empty[] = {
        {0x06000014, 0x0c}, {0x060000e0, 0x20}, {0x06000140, 0x20}, {0x060002e0, 0x20}, {0x06000400, 0x20},
        {0x06000500, 0x20}, {0x06000800, 0x20}, {0x06001000, 0x20}, {0x06010000, 0x20}, {0x06100000, 0x20},
        {0x06800000, 0x20}, {0x06ffffe0, 0x20},
        {0x0d800024, 0x1c}, {0x0d800040, 0x20}, {0x0d800100, 0x20}, {0x0d801000, 0x20}, {0x0d900000, 0x20},
        {0x0dffffe0, 0x20},
    };

    // Reads base + step * 2^n and the last such word before end. Returns how
    // many differ from expected, and counts the reads.
    static int mirrorErrors(uint32_t base, uint32_t from, uint32_t end, uint32_t add, uint32_t last, uint32_t expected,
                            int* reads) {
        int errors = 0;
        for (uint32_t off = from; off <= end; off <<= 1) {
            uint32_t addr = off == end ? last : base + off + add;
            int bad = 0;
            uint32_t v = stableWord(addr, &bad);
            (*reads)++;
            if (bad || v != expected) {
                ramsyscall_printf("  %08x reads %08x, not %08x\n", addr, v, expected);
                errors++;
            }
        }
        return errors;
    }

#if POCKETSTATION_WRITES
    enum { RANGE_RAM, RANGE_ZERO, RANGE_LCD };

    // Writes a pattern to addr and the old value after it. Returns how many
    // reads went against what the kind of range does. In the LCD block, only
    // the lower halves of LCD_MODE and LCD_CAL are compared, and the GUI may
    // repaint VRAM, so that only must not take the pattern.
    static int writeErrors(uint32_t addr, const uint32_t* regs, int nregs, int kind) {
        const uint32_t pattern = 0x5aa5c33c;
        static uint32_t before[8];
        int bad = 0;
        int errors = 0;
        for (int i = 0; i < nregs; i++) before[i] = stableWord(regs[i], &bad);
        uint32_t old = stableWord(addr, &bad);
        if (bad || old == pattern || (kind == RANGE_ZERO && old != 0)) {
            ramsyscall_printf("WT %08x reads %08x, not written\n", addr, old);
            return 1;
        }
        if (!writeWord(addr, pattern)) errors++;
        uint32_t back = stableWord(addr, &bad);
        ramsyscall_printf("WT %08x old %08x, wrote %08x, reads %08x\n", addr, old, pattern, back);
        if (kind == RANGE_RAM ? back != pattern : back == pattern) errors++;
        if (kind == RANGE_ZERO && back != 0) errors++;
        for (int i = 0; i < nregs; i++) {
            uint32_t after = stableWord(regs[i], &bad);
            int changed = after != before[i];
            if (kind == RANGE_LCD) changed = i < 2 ? ((after ^ before[i]) & 0xffff) != 0 : after == pattern;
            if (!changed) continue;
            ramsyscall_printf("WT   reg %08x %08x -> %08x\n", regs[i], before[i], after);
            errors++;
        }
        int restored = 0;
        for (int i = 0; i < 5 && !restored; i++) {
            int restoreBad = 0;
            restored = writeWord(addr, kind == RANGE_LCD ? 0 : old);
            if (kind != RANGE_LCD && stableWord(addr, &restoreBad) != old) restored = 0;
        }
        return errors + bad + !restored;
    }
#endif
)

CESTER_BEFORE_ALL(pocketstation,
    linkUp();
)

CESTER_MAYBE_TEST(link_and_controls, pocketstation,
    cester_assert_int_ge(s_port, 0);
    int bad = 0;
    // The first ROM opcode is the reset vector, ldr r15,[pc,imm]. The offset is
    // 208h in kernel C110, and other versions may differ.
    uint32_t rom = stableWord(0x04000000, &bad);
    uint32_t lcdMode = stableWord(0x0d000000, &bad) & 0xffff;
    ramsyscall_printf("ROM %08x LCD_MODE %08x\n", rom, lcdMode);
    cester_assert_int_eq(bad, 0);
    cester_assert_uint_eq(rom & 0xfffff000, 0xe59ff000);
    cester_assert_uint_ne(lcdMode, 0);
)

CESTER_MAYBE_TEST(ranges_without_register_read_zero, pocketstation,
    int bad = 0;
    int nonzero = 0;
    static uint8_t b[0x20];
    for (unsigned i = 0; i < sizeof(s_empty) / sizeof(s_empty[0]); i++) {
        if (!readStable(s_empty[i].addr, b, s_empty[i].len)) bad++;
        for (int j = 0; j < s_empty[i].len; j++) {
            if (!b[j]) continue;
            ramsyscall_printf("  %08x reads %02x\n", s_empty[i].addr + j, b[j]);
            nonzero++;
        }
    }
    cester_assert_int_eq(bad, 0);
    cester_assert_int_eq(nonzero, 0);
)

// The LCD block returns the last word read from LCD_VRAM where it has no
// register, and in the upper half of LCD_MODE and LCD_CAL. A read elsewhere in
// between does not change it. The link reads a word as two halves, and the
// GUI repaints the screen, so each word is taken from the read itself.
CESTER_MAYBE_TEST(lcd_block_repeats_vram, pocketstation,
    static const uint32_t empty[] = {0x0d000008, 0x0d0000fc, 0x0d000180, 0x0d000200, 0x0d001100, 0x0d100100, 0x0d7ffffc};
    static uint8_t vram[0x80];
    int bad = 0;
    int words = 0;
    int errors = 0;
    uint32_t previous = 0;
    uint32_t rom = stableWord(0x04000000, &bad);
    if (!readBlock(0x0d000100, 0x80, 1)) bad++;
    for (int i = 0; i < 0x80; i++) vram[i] = s_rx[10 + i];
    for (int i = 0; i < 0x80 && words < 5; i += 4) {
        int ok;
        if (!(vram[i + 2] | vram[i + 3])) continue;
        uint32_t v = readWord(0x0d000100 + i, &ok);
        if (!ok) bad++;
        if ((v >> 16) == 0 || (v >> 16) == (previous >> 16)) continue;
        previous = v;
        words++;
        if (stableWord(0x04000000, &bad) != rom) errors++;
        for (unsigned j = 0; j < sizeof(empty) / sizeof(empty[0]); j++) {
            uint32_t e = stableWord(empty[j], &bad);
            if (e == v) continue;
            ramsyscall_printf("  %08x reads %08x, not %08x\n", empty[j], e, v);
            errors++;
        }
        uint32_t mode = stableWord(0x0d000000, &bad);
        uint32_t cal = stableWord(0x0d000004, &bad);
        ramsyscall_printf("VRAM %08x LCD_MODE %08x LCD_CAL %08x\n", v, mode, cal);
        if ((mode >> 16) != (v >> 16) || (cal >> 16) != (v >> 16)) errors++;
    }
    cester_assert_int_eq(bad, 0);
    cester_assert_int_eq(words, 5);
    cester_assert_int_eq(errors, 0);
)

// While the kernel is in a transfer, which is the only time the link can look,
// the communication block reads 2 where it has no register.
CESTER_MAYBE_TEST(com_range_reads_two, pocketstation,
    int bad = 0;
    int errors = 0;
    int reads = 0;
    uint32_t ctrl1 = stableWord(0x0c000010, &bad);
    ramsyscall_printf("COM_CTRL1 %08x\n", ctrl1);
    cester_assert_int_eq(bad, 0);
    cester_assert_uint_eq(ctrl1, 3);
    errors += mirrorErrors(0x0c000000, 0x20, 0x800000, 0, 0x0c7ffffc, 2, &reads);
    errors += mirrorErrors(0x0c00000c, 0x10, 0x10, 0, 0x0c00000c, 2, &reads);
    errors += mirrorErrors(0x0c00001c, 0x10, 0x10, 0, 0x0c00001c, 2, &reads);
    cester_assert_int_eq(errors, 0);
    cester_assert_int_eq(reads, 21);
)

// The two write only addresses of the interrupt block read as the mask, like
// the rest of the block.
CESTER_MAYBE_TEST(int_mask_mirrors, pocketstation,
    int bad = 0;
    int errors = 0;
    int reads = 0;
    uint32_t latch = stableWord(0x0a000000, &bad);
    uint32_t mask = stableWord(0x0a000008, &bad);
    uint32_t clr = stableWord(0x0a00000c, &bad);
    uint32_t ack = stableWord(0x0a000010, &bad);
    ramsyscall_printf("INT_LATCH %08x MASK %08x 0A00000C %08x 0A000010 %08x\n", latch, mask, clr, ack);
    cester_assert_int_eq(bad, 0);
    cester_assert_uint_ne(mask, 0);
    cester_assert_uint_ne(mask, latch);
    cester_assert_uint_eq(clr, mask);
    cester_assert_uint_eq(ack, mask);
    errors += mirrorErrors(0x0a000000, 0x20, 0x800000, 0, 0x0a7ffffc, mask, &reads);
    cester_assert_int_eq(errors, 0);
    cester_assert_int_eq(reads, 19);
)

CESTER_MAYBE_TEST(clk_mode_mirrors, pocketstation,
    int bad = 0;
    int errors = 0;
    int reads = 0;
    uint32_t mode = stableWord(0x0b000000, &bad);
    ramsyscall_printf("CLK_MODE %08x\n", mode);
    cester_assert_int_eq(bad, 0);
    // The PLL is locked, bits 5 to 15 read as zero.
    cester_assert_uint_eq(mode & 0xfff0, 0x10);
    errors += mirrorErrors(0x0b000000, 4, 0x800000, 0, 0x0b7ffffc, mode, &reads);
    cester_assert_int_eq(errors, 0);
    cester_assert_int_eq(reads, 22);
)

// Even words of the infrared block read as IRDA_MODE, odd ones as IRDA_DATA.
CESTER_MAYBE_TEST(irda_mirrors, pocketstation,
    int bad = 0;
    int errors = 0;
    int reads = 0;
    uint32_t mode = stableWord(0x0c800000, &bad);
    uint32_t data = stableWord(0x0c800004, &bad);
    ramsyscall_printf("IRDA_MODE %08x IRDA_DATA %08x\n", mode, data);
    cester_assert_int_eq(bad, 0);
    cester_assert_uint_ne(mode, data);
    errors += mirrorErrors(0x0c800000, 8, 0x800000, 0, 0x0cfffff8, mode, &reads);
    errors += mirrorErrors(0x0c800000, 8, 0x800000, 4, 0x0cfffffc, data, &reads);
    cester_assert_int_eq(errors, 0);
    cester_assert_int_eq(reads, 42);
)

CESTER_MAYBE_TEST(iop_and_dac, pocketstation,
    int bad = 0;
    static uint32_t r[10];
    for (int i = 0; i < 10; i++) {
        r[i] = stableWord(0x0d800000 + i * 4, &bad);
        ramsyscall_printf("%08x reads %08x\n", 0x0d800000 + i * 4, r[i]);
    }
    cester_assert_int_eq(bad, 0);
    // Controls: the direction bits are set, the docking flag is up, and the
    // LED is off, so its bit in the output register is 1.
    cester_assert_uint_eq(r[0], 0x0f);
    cester_assert_uint_eq(r[3] & 0x12, 0x12);
    // IOP_STOP and IOP_START do not return the output register.
    cester_assert_uint_eq(r[1], 0);
    cester_assert_uint_eq(r[2], 0);
    // 0D800018h and 0D80001Ch. DAC_CTRL is 0 with the sound off, so this does
    // not tell a mirror of it from nothing.
    cester_assert_uint_eq(r[6], 0);
    cester_assert_uint_eq(r[7], 0);
)

// A 16bit load from the upper half of an RTC register gives the upper half of
// RTC_TIME. The link reads 16 bits at a time, so the upper half of RTC_DATE is
// out of its reach. FUNC 00h has the kernel read date and time with 32bit
// loads: day, month, year, century, second, minute, hour, day of week.
CESTER_MAYBE_TEST(rtc_upper_halves, pocketstation,
    int good = 0;
    int tries;
    static uint8_t t[8];
    static uint8_t date[4];
    static uint8_t e[2];
    static uint8_t a[2];
    // A second try covers an hour that changes between the reads.
    for (tries = 0; tries < 2 && !good; tries++) {
        for (int i = 0; i < 14; i++) s_tx[i] = 0;
        s_tx[0] = 0x81;
        s_tx[1] = 0x5b;
        transact(s_port, 14);
        good = allAcked(14) && s_rx[3] == 0 && s_rx[4] == 8 && s_rx[13] == 0xff;
        for (int i = 0; i < 8; i++) t[i] = s_rx[5 + i];
        good = readStable(0x0b80000c, date, 4) && good;
        good = readStable(0x0b80000e, e, 2) && good;
        good = readStable(0x0b80000a, a, 2) && good;
        good = good && a[0] == t[6] && a[1] == t[7];
    }
    ramsyscall_printf("day %02x month %02x year %02x hour %02x dow %02x: DATE %02x%02x%02x%02x 0E %02x%02x 0A %02x%02x\n",
                      t[0], t[1], t[2], t[6], t[7], date[3], date[2], date[1], date[0], e[1], e[0], a[1], a[0]);
    cester_assert_int_eq(good, 1);
    cester_assert_uint_eq(date[0], t[0]);
    cester_assert_uint_eq(date[1], t[1]);
    // With the year equal to the hour, date[2] fits both registers.
    if (t[2] == t[6]) ramsyscall_printf("  year and hour are equal, bits 16-23 say nothing\n");
    cester_assert_uint_eq(date[2], t[6]);
    cester_assert_uint_eq(date[3], t[7]);
    cester_assert_uint_eq(e[0], t[6]);
    cester_assert_uint_eq(e[1], t[7]);
)

// Both read 4 with the CPU at 4MHz: the flash is ready, no wait state. Equal
// values do not show that the two are one register.
CESTER_MAYBE_TEST(f_wait_reads, pocketstation,
    int bad = 0;
    uint32_t w1 = stableWord(0x0600000c, &bad);
    uint32_t w2 = stableWord(0x06000010, &bad);
    ramsyscall_printf("F_WAIT1 %08x F_WAIT2 %08x\n", w1, w2);
    cester_assert_int_eq(bad, 0);
    cester_assert_uint_eq(w1, 4);
    cester_assert_uint_eq(w2, 4);
)

// The extra flash is 100h bytes. The contents belong to the unit, and its
// first word is the serial number, which is never printed.
CESTER_MAYBE_TEST(extra_flash, pocketstation,
    int bad = 0;
    static uint8_t x[0x100];
    s_hideData = 1;
    if (!readStable(0x06000300, x, 0x80)) bad++;
    s_hideData = 0;
    if (!readStable(0x06000380, x + 0x80, 0x80)) bad++;
    uint32_t cal = stableWord(0x0d000004, &bad) & 0xffff;
    int same = 1;
    for (int i = 4; i < 0x100; i += 2) {
        int v = x[i] | (x[i + 1] << 8);
        if (v) ramsyscall_printf("  %08x %04x\n", 0x06000300 + i, v);
    }
    for (int i = 0; i < 0x80; i++) {
        if (x[i] != x[0x80 + i]) same = 0;
    }
    ramsyscall_printf("LCD_CAL %08x, other halfwords 0000\n", cal);
    cester_assert_int_eq(bad, 0);
    // The kernel copies the calibration value from here to LCD_CAL.
    cester_assert_uint_ne(cal, 0);
    cester_assert_uint_eq(x[8] & 0x3f, cal);
    // The second half is not a mirror of the first.
    cester_assert_int_eq(same, 0);
)

#if POCKETSTATION_TIMER
// Reload writes against a stopped and a running timer. Timer 2 is stopped and
// its interrupt is masked. At 1/512 of the clock it does not reach zero here.
CESTER_MAYBE_TEST(timer_reload_while_running, pocketstation,
    const uint32_t reloadReg = 0x0a800020;
    const uint32_t countReg = 0x0a800024;
    const uint32_t modeReg = 0x0a800028;
    int bad = 0;
    uint32_t mask = stableWord(0x0a000008, &bad);
    uint32_t reload = stableWord(reloadReg, &bad);
    uint32_t mode = stableWord(modeReg, &bad);
    uint32_t count = stableWord(countReg, &bad);
    ramsyscall_printf("before: RELOAD %08x COUNT %08x MODE %08x MASK %08x\n", reload, count, mode, mask);
    int idle = !bad && !(mode & 4) && !(mask & 0x2000);
    cester_assert_int_eq(idle, 1);
    if (idle) {
        int ok[8];
        int wrote = writeWord(reloadReg, 0x7234);
        uint32_t stopped = stableWord(reloadReg, &bad);
        uint32_t stoppedCount = stableWord(countReg, &bad);
        wrote += writeWord(modeReg, 6);
        uint32_t count1 = readWord(countReg, &ok[0]);
        uint32_t running = stableWord(reloadReg, &bad);
        wrote += writeWord(reloadReg, 0x5678);
        uint32_t ignored = stableWord(reloadReg, &bad);
        uint32_t count2 = readWord(countReg, &ok[1]);
        wrote += writeWord(modeReg, mode);
        uint32_t after = stableWord(reloadReg, &bad);
        uint32_t count3 = stableWord(countReg, &bad);
        wrote += writeWord(reloadReg, 0x5678);
        uint32_t again = stableWord(reloadReg, &bad);
        uint32_t againCount = stableWord(countReg, &bad);

        uint32_t endReload = ~reload;
        uint32_t endMode = ~mode;
        for (int i = 0; i < 5 && (endReload != reload || endMode != mode); i++) {
            int restoreBad = 0;
            if (i) busyLoop(300000);
            writeWord(modeReg, mode);
            writeWord(reloadReg, reload);
            endReload = stableWord(reloadReg, &restoreBad);
            endMode = stableWord(modeReg, &restoreBad);
        }
        uint32_t endCount = stableWord(countReg, &bad);

        ramsyscall_printf("stopped, wrote 7234: RELOAD %08x COUNT %08x\n", stopped, stoppedCount);
        ramsyscall_printf("started: COUNT %08x RELOAD %08x\n", count1, running);
        ramsyscall_printf("running, wrote 5678: RELOAD %08x COUNT %08x\n", ignored, count2);
        ramsyscall_printf("stopped: RELOAD %08x COUNT %08x\n", after, count3);
        ramsyscall_printf("stopped, wrote 5678: RELOAD %08x COUNT %08x\n", again, againCount);
        ramsyscall_printf("restored: RELOAD %08x COUNT %08x MODE %08x\n", endReload, endCount, endMode);
        cester_assert_int_eq(wrote, 5);
        cester_assert_int_eq(bad, 0);
        cester_assert_int_eq(ok[0] && ok[1], 1);
        cester_assert_uint_eq(stopped, 0x7234);
        cester_assert_uint_eq(running, 0x7234);
        // The timer was counting down around the write.
        cester_assert_uint_lt(count1, 0x7235);
        cester_assert_uint_lt(count2, count1);
        cester_assert_uint_eq(ignored, 0x7234);
        cester_assert_uint_eq(after, 0x7234);
        cester_assert_uint_eq(again, 0x5678);
        cester_assert_uint_eq(endReload, reload);
        cester_assert_uint_eq(endMode, mode);
        cester_assert_uint_eq(endCount, count);
    }
)

#endif

#if POCKETSTATION_WRITES
// Ranges without a register do not keep a pattern, and the block's readable
// registers do not change. Kernel RAM 0F4h, in bytes the kernel does not use,
// is the control: it keeps the pattern, and gets its old value back.
CESTER_MAYBE_TEST(writes_to_ranges_without_register, pocketstation,
    static const uint32_t lcd[] = {0x0d000000, 0x0d000004, 0x0d000100, 0x0d00017c};
    static const uint32_t batt[] = {0x0d800000, 0x0d800004, 0x0d80000c, 0x0d800010, 0x0d800014, 0x0d800020};
    static const uint32_t flash[] = {0x06000000, 0x06000004, 0x06000008, 0x0600000c,
                                     0x06000010, 0x06000100, 0x0600013c};
    int control = writeErrors(0x000000f4, 0, 0, RANGE_RAM);
    cester_assert_int_eq(control, 0);
    // Without the control, a write that did nothing would look the same.
    if (control == 0) {
        int errors = 0;
        errors += writeErrors(0x0d000008, lcd, 4, RANGE_LCD);
        errors += writeErrors(0x0d000180, lcd, 4, RANGE_LCD);
        errors += writeErrors(0x0d000500, lcd, 4, RANGE_LCD);
        errors += writeErrors(0x0d800024, batt, 6, RANGE_ZERO);
        errors += writeErrors(0x0d800100, batt, 6, RANGE_ZERO);
        errors += writeErrors(0x06000014, flash, 7, RANGE_ZERO);
        errors += writeErrors(0x06000140, flash, 7, RANGE_ZERO);
        errors += writeErrors(0x06000400, flash, 7, RANGE_ZERO);
        errors += writeErrors(0x06001000, flash, 7, RANGE_ZERO);
        cester_assert_int_eq(errors, 0);
    }
)
#endif
