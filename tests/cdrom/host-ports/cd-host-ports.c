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

// The CD-ROM ports seen from the CPU: which banks read HINTMSK and HINTSTS,
// how deep the parameter and result FIFOs are and what happens past the end,
// and what 16-bit and 32-bit accesses do with DEV5 auto increment (bit 13 of
// 1F801018h) off and on. No disc is needed.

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

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

#include "cester-cdports.c"

CESTER_BODY(
    #define DEV5_CTRL (*(volatile uint32_t *)0xbf801018)

    static uint32_t s_dev5;

    static void autoIncrement(int on) {
        DEV5_CTRL = (s_dev5 & ~0x2000) | (on ? 0x2000 : 0);
        (void)DEV5_CTRL;
    }
    static void restoreDev5(void) {
        DEV5_CTRL = s_dev5;
        (void)DEV5_CTRL;
    }

    static void store16(int reg, uint32_t v) {
        __asm__ volatile("sh %0, 0(%1)" : : "r"(v), "r"(CDP_BASE + reg) : "memory");
    }
    static void store32(int reg, uint32_t v) {
        __asm__ volatile("sw %0, 0(%1)" : : "r"(v), "r"(CDP_BASE + reg) : "memory");
    }
    static uint32_t load16(int reg) {
        uint32_t v;
        __asm__ volatile("lhu %0, 0(%1)\nnop" : "=r"(v) : "r"(CDP_BASE + reg) : "memory");
        return v;
    }
    static uint32_t load32(int reg) {
        uint32_t v;
        __asm__ volatile("lw %0, 0(%1)\nnop" : "=r"(v) : "r"(CDP_BASE + reg) : "memory");
        return v;
    }

    static void setMask(uint8_t mask) {
        cdpBank(1);
        CDP_REG(2) = mask;
    }

    static uint32_t readAllBanks(void) {
        uint32_t v = 0;
        for (int b = 0; b < 4; b++) {
            cdpBank(b);
            v |= (uint32_t)CDP_REG(3) << (b * 8);
        }
        return v;
    }

    // Test 20h: four response bytes, the controller's date and version, so
    // that no byte of the answer is the 00h used as padding. Left unread.
    static int leaveVersionPending(void) {
        cdpBank(0);
        CDP_REG(2) = 0x20;
        CDP_REG(1) = 0x19;
        return cdpWaitCause(2000);
    }

    // A store to ADDRESS from bank 0, then the bank it left, the cause it
    // produced within 100 ms and the interrupt mask. Packed for one compare:
    // bank << 16 | cause << 8 | HINTMSK.
    static uint32_t wideStore(int inc, int size, uint32_t v) {
        setMask(0x1f);
        cdpBank(0);
        autoIncrement(inc);
        if (size == 2) {
            store16(0, v);
        } else {
            store32(0, v);
        }
        uint32_t bank = CDP_REG(0) & 3;
        restoreDev5();
        uint32_t cause = cdpWaitCause(100);
        cdpBank(0);
        uint32_t mask = CDP_REG(3);
        cdpAck();
        uint32_t r = (bank << 16) | (cause << 8) | mask;
        ramsyscall_printf("CDPORT inc=%d s%c %08x -> bank %d cause %d mask %02x\n", inc, size == 2 ? 'h' : 'w', v, bank,
                          cause, mask);
        return r;
    }
)

CESTER_BEFORE_ALL(cd_host_ports,
    s_dev5 = DEV5_CTRL;
    cdpBegin();
)

CESTER_AFTER_ALL(cd_host_ports,
    restoreDev5();
    cdpEnd();
)

// 1F801803h reads HINTMSK in banks 0 and 2 and HINTSTS in banks 1 and 3.
// Bits 5-7 read as 1 in both.
CESTER_TEST(mask_and_status_banks, cd_host_ports,
    setMask(0x18);
    uint32_t idle18 = readAllBanks();
    setMask(0x07);
    uint32_t idle07 = readAllBanks();
    cdpBank(0);
    CDP_REG(1) = 1;
    int cause = cdpWaitCause(2000);
    uint32_t ack07 = readAllBanks();
    setMask(0x18);
    uint32_t ack18 = readAllBanks();
    cdpAck();
    setMask(0x1f);
    ramsyscall_printf("CDPORT banks 3..0: idle %08x %08x acknowledge %08x %08x\n", idle18, idle07, ack18, ack07);
    cester_assert_int_eq(3, cause);
    cester_assert_uint_eq(0xe0f8e0f8, idle18);
    cester_assert_uint_eq(0xe0e7e0e7, idle07);
    cester_assert_uint_eq(0xe3f8e3f8, ack18);
    cester_assert_uint_eq(0xe3e7e3e7, ack07);
)

// PRMWRDY goes to 0 with the 16th parameter byte. The flags follow a counter
// that wraps at 32: a 17th byte sets PRMWRDY again, and after the 32nd the
// FIFO reports empty.
CESTER_MAYBE_TEST(parameter_fifo_depth, cd_host_ports,
    static uint8_t flags[49];
    cdpBank(0);
    flags[0] = CDP_REG(0) & 0x18;
    for (int i = 1; i <= 48; i++) {
        CDP_REG(2) = i;
        flags[i] = CDP_REG(0) & 0x18;
    }
    cdpAck();
    uint8_t cleared = CDP_REG(0) & 0x18;
    ramsyscall_printf("CDPORT prm flags:");
    for (int i = 0; i <= 48; i++) ramsyscall_printf(" %02x", flags[i]);
    ramsyscall_printf(" cleared %02x\n", cleared);
    for (int i = 0; i <= 48; i++) {
        uint8_t expected = 0x10;
        if ((i % 32) == 0) expected = 0x18;
        if ((i % 32) == 16) expected = 0x00;
        cester_assert_uint_eq(expected, flags[i]);
    }
    cester_assert_uint_eq(0x18, cleared);
)

// CLRPRM works every time when it is written alone or together with the cause
// bits. In a second write right behind a first one it is often lost: this
// is printed only, since the number changes from one power-on to the next.
CESTER_MAYBE_TEST(clear_parameters, cd_host_ports,
    int left[4];
    for (int way = 0; way < 4; way++) {
        left[way] = 0;
        for (int n = 0; n < 100; n++) {
            cdpAck();
            cdpBank(0);
            CDP_REG(2) = 0x11;
            cdpBank(1);
            if (way == 0) CDP_REG(3) = 0x1f;
            if (way == 1) CDP_REG(3) = 0x40;
            if (way == 2) CDP_REG(3) = 0x5f;
            if (way == 3) {
                CDP_REG(3) = 0x1f;
                CDP_REG(3) = 0x40;
            }
            cdpDelay(1);
            if (!(CDP_REG(0) & 8)) left[way]++;
        }
    }
    cdpAck();
    ramsyscall_printf("CDPORT not cleared, of 100: 1Fh %d, 40h %d, 5Fh %d, 1Fh then 40h %d\n", left[0], left[1],
                      left[2], left[3]);
    cester_assert_int_eq(100, left[0]);
    cester_assert_int_eq(0, left[1]);
    cester_assert_int_eq(0, left[2]);
)

// The result FIFO holds 16 bytes: the answer, 00h up to 16 bytes, then the
// same 16 bytes again. RSLRRDY is 0 only once the exact length of the answer
// has been read. One read more sets it again, and it comes back to 0 after
// 32 more reads.
CESTER_MAYBE_TEST(result_fifo_depth, cd_host_ports,
    static uint8_t value[40];
    static uint8_t ready[41];
    int cause = leaveVersionPending();
    for (int i = 0; i < 40; i++) {
        ready[i] = (CDP_REG(0) >> 5) & 1;
        value[i] = CDP_REG(1);
    }
    ready[40] = (CDP_REG(0) >> 5) & 1;
    cdpAck();
    ramsyscall_printf("CDPORT result:");
    for (int i = 0; i < 40; i++) ramsyscall_printf(" %02x", value[i]);
    ramsyscall_printf("\nCDPORT ready:");
    for (int i = 0; i < 41; i++) ramsyscall_printf(" %d", ready[i]);
    ramsyscall_printf("\n");
    cester_assert_int_eq(3, cause);
    int nonZero = 0;
    for (int i = 0; i < 4; i++) {
        if (value[i]) nonZero++;
    }
    cester_assert_int_eq(4, nonZero);
    for (int i = 4; i < 16; i++) cester_assert_uint_eq(0, value[i]);
    for (int i = 16; i < 40; i++) cester_assert_uint_eq(value[i - 16], value[i]);
    for (int i = 0; i < 41; i++) cester_assert_int_eq((i % 32) != 4, ready[i]);
)

// Auto increment off, as the BIOS leaves it: every byte of a wide load comes
// from the addressed register. HSTS is 39h here: bank 1, parameter FIFO empty
// and writable, result ready.
// Auto increment on: the bytes come from 1F801800h to 1F801803h, and the load
// takes one byte out of the result FIFO.
CESTER_MAYBE_TEST(wide_loads, cd_host_ports,
    cester_assert_uint_eq(0, s_dev5 & 0x2000);
    int cause0 = leaveVersionPending();
    autoIncrement(0);
    uint32_t fixedWord = load32(0);
    uint32_t fixedHalf = load16(0);
    restoreDev5();
    uint8_t first = CDP_REG(1);
    uint8_t second = CDP_REG(1);
    cdpAck();
    int cause1 = leaveVersionPending();
    autoIncrement(1);
    uint32_t stepWord = load32(0);
    uint32_t stepWord2 = load32(0);
    uint32_t stepHalf = load16(0);
    uint32_t stepHalf2 = load16(2);
    restoreDev5();
    cdpAck();
    ramsyscall_printf("CDPORT loads: fixed %08x %04x, version %02x %02x, step %08x %08x %04x %04x\n", fixedWord,
                      fixedHalf, first, second, stepWord, stepWord2, stepHalf, stepHalf2);
    cester_assert_int_eq(3, cause0);
    cester_assert_int_eq(3, cause1);
    cester_assert_uint_eq(0x39393939, fixedWord);
    cester_assert_uint_eq(0x3939, fixedHalf);
    cester_assert_uint_ne(first, second);
    cester_assert_uint_eq(0xe3000039 | (first << 8), stepWord & 0xff00ffff);
    cester_assert_uint_eq(0xe3000039 | (second << 8), stepWord2 & 0xff00ffff);
    cester_assert_uint_eq(0x39, stepHalf & 0xff);
    cester_assert_uint_eq(0xe3, stepHalf2 >> 8);
)

// Auto increment off: a wide store writes every one of its bytes, low byte
// first, to the addressed register. ADDRESS keeps the last one, and no other
// register is touched: 0100h does not start command 01h.
CESTER_MAYBE_TEST(wide_stores_fixed, cd_host_ports,
    uint32_t r;
    r = wideStore(0, 2, 0x0102);
    cester_assert_uint_eq(0x100ff, r);
    r = wideStore(0, 2, 0x0201);
    cester_assert_uint_eq(0x200ff, r);
    r = wideStore(0, 2, 0x0100);
    cester_assert_uint_eq(0x100ff, r);
    r = wideStore(0, 4, 0x03000102);
    cester_assert_uint_eq(0x300ff, r);
    r = wideStore(0, 4, 0x01030002);
    cester_assert_uint_eq(0x100ff, r);
    r = wideStore(0, 4, 0x02010300);
    cester_assert_uint_eq(0x200ff, r);
    r = wideStore(0, 4, 0x00150001);
    cester_assert_uint_eq(0x000ff, r);
)

// Auto increment on: the bytes go to consecutive registers, and the bank
// written by byte 0 already applies to byte 1. 0100h selects bank 0 and
// starts GetStat; 00150001h selects bank 1 and sets HINTMSK to 15h.
CESTER_MAYBE_TEST(wide_stores_step, cd_host_ports,
    uint32_t r;
    r = wideStore(1, 2, 0x0100);
    cester_assert_uint_eq(0x003ff, r);
    r = wideStore(1, 4, 0x00150001);
    cester_assert_uint_eq(0x100f5, r);
    setMask(0x1f);
)

// Halfword stores to PARAMETER push two bytes each: the FIFO is full after
// eight. Eight byte stores leave it half full.
CESTER_MAYBE_TEST(halfword_parameters, cd_host_ports,
    uint32_t half = 0;
    uint32_t byte = 0;
    cdpBank(0);
    for (int i = 0; i < 8; i++) {
        store16(2, 0x2211);
        half = (half << 1) | ((CDP_REG(0) >> 4) & 1);
    }
    cdpAck();
    cdpBank(0);
    for (int i = 0; i < 8; i++) {
        CDP_REG(2) = 0x11;
        byte = (byte << 1) | ((CDP_REG(0) >> 4) & 1);
    }
    cdpAck();
    ramsyscall_printf("CDPORT PRMWRDY after each store: halfword %02x byte %02x\n", half, byte);
    cester_assert_uint_eq(0xfe, half);
    cester_assert_uint_eq(0xff, byte);
)

CESTER_TEST(drive_still_answers, cd_host_ports,
    int answers = cdpAnswers();
    ramsyscall_printf("GetStat: size %d, %02x\n", s_cdpRespSize, s_cdpResp[0]);
    cester_assert_int_eq(1, answers);
    cester_assert_uint_eq(s_dev5, DEV5_CTRL);
)
