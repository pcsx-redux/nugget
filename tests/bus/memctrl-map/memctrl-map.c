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

// The memory control registers at 1F801000h-1F801023h: which bits they keep,
// what a new base address or size does to a region, and which addresses the SPU
// timings cover. Then the addresses in the I/O area that hold no register.
//
// Every access that may end in a bus error runs through trap.s, uncached.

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
#include "../../cpu/exception-state/frag.h"
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
#define R32(a) (*(volatile uint32_t *)(a))
#define R16(a) (*(volatile uint16_t *)(a))
#define DEV0_BASE 0xbf801000
#define DEV8_BASE 0xbf801004
#define DEV0_SIZE 0xbf801008
#define DEV1_SIZE 0xbf80100c
#define DEV4_SIZE 0xbf801014
#define DEV8_SIZE 0xbf80101c
#define COM_DELAY 0xbf801020
#define SIZE(n) ((uint32_t)(n) << 16)
#define ARM(i, insn) *p = 0x11223344; __asm__ volatile(insn : : "r"(0xaabbccdd), "r"(p) : "memory"); good += *p == want[i];

    static uint32_t s_ops[FRAG_WORDS];
    static unsigned s_n;
    static uint32_t s_mark;
    static uint32_t s_saved[9];
    static uint32_t s_ram[2] __attribute__((aligned(8)));
    static int s_interruptsWereEnabled;

    static void op(uint32_t o) { s_ops[s_n++] = o; }
    static void begin() {
        fragInit();
        trapClear();
        s_n = 0;
        s_mark = (s_mark & 0xfff) + 0x1001;
    }
    static unsigned run(uint32_t seg) {
        op(OP_JR(RA));
        op(OP_ADDIU(FP, 0, s_mark));
        fragLoad(s_ops, s_n);
        trapRun(ALIAS(s_code, seg), seg == KSEG1 ? 1 : 2);
        return s_trap.count ? excCode() : s_trap.regs[FP] == s_mark ? NONE : LOST;
    }

    static void restore() {
        for (unsigned i = 0; i < 9; i++) R32(DEV0_BASE + 4 * i) = s_saved[i];
        (void)R32(COM_DELAY);
    }

    // Loads a word with two registers changed for the time of the load. Returns
    // the exception, or NONE.
    static unsigned load(uint32_t address, uint32_t reg, uint32_t value, uint32_t reg2, uint32_t value2) {
        begin();
        s_trap.in[0] = address;
        op(OP_LW(V0, 0, A0));
        op(OP_NOP);
        op(OP_NOP);
        R32(reg) = value;
        R32(reg2) = value2;
        unsigned e = run(KSEG1);
        restore();
        return e;
    }

    // Reads an address with known traffic on the internal bus. The opcodes
    // behind the load are 34005001h, 34005002h, and so on.
    enum { UNCACHED, CACHED, CACHED_AFTER_LOAD, ICACHE_OFF };
    static uint32_t s_read;
    static unsigned readBus(uint32_t opcode, uint32_t address, unsigned mode) {
        begin();
        s_ram[0] = 0xc0de1234;
        s_trap.in[0] = address;
        s_trap.in[1] = 0x0001e988;
        s_trap.in[2] = ALIAS(s_ram, KSEG1);
        s_trap.in[3] = mode == ICACHE_OFF ? 0x0001e188 : 0x0001e988;
        op(OP_LUI(T0, 0xfffe));
        op(OP_SW(A3, 0x130, T0));
        for (unsigned i = 0; i < 10; i++) op(OP_ORI(0, 0, 0x4000 + i));
        op(mode == CACHED_AFTER_LOAD ? OP_LW(V1, 0, A2) : OP_ORI(0, 0, 0x4010));
        op(OP_ORI(0, 0, 0x4011));
        op(OP_ORI(0, 0, 0x4012));
        op(opcode);
        for (unsigned i = 1; i < 9; i++) op(OP_ORI(0, 0, 0x5000 + i));
        op(OP_SW(A1, 0x130, T0));
        op(OP_NOP);
        op(OP_NOP);
        unsigned e = run(mode == UNCACHED ? KSEG1 : KSEG0);
        s_read = s_trap.regs[V0];
        return e;
    }
)

CESTER_BEFORE_ALL(memctrl_map,
    s_interruptsWereEnabled = enterCriticalSection();
    for (unsigned i = 0; i < 9; i++) s_saved[i] = R32(DEV0_BASE + 4 * i);
)

CESTER_AFTER_ALL(memctrl_map,
    restore();
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

// Bits 16-20 of the Delay/Size registers are left out: a large size opens a
// window over the I/O registers. The two movable windows are at their smallest
// while their base changes, for the same reason.
CESTER_MAYBE_TEST(bits_that_stick, memctrl_map,
    static const uint32_t kept[9] = {0x00ffffff, 0x00ffffff, 0xaf00ffff, 0x2f00ffff, 0x2f00ffff,
                                     0x2f00ffff, 0x2f00ffff, 0x2f00ffff, 0x0003ffff};
    for (unsigned r = 0; r < 9; r++) {
        uint32_t reg = DEV0_BASE + 4 * r;
        uint32_t skip = r >= 2 && r < 8 ? 0x001f0000 : 0;
        uint32_t ones = 0;
        uint32_t zeros = 0;
        for (unsigned bit = 0; bit < 32; bit++) {
            if (skip & (1u << bit)) continue;
            R32(DEV0_SIZE) = s_saved[2] & ~SIZE(0x1f);
            R32(DEV8_SIZE) = s_saved[7] & ~SIZE(0x1f);
            R32(reg) = s_saved[r] | (1u << bit);
            uint32_t set = R32(reg);
            R32(reg) = s_saved[r] & ~(1u << bit);
            uint32_t clear = R32(reg);
            restore();
            ones |= set & (1u << bit);
            zeros |= ~clear & (1u << bit);
        }
        ramsyscall_printf("  %08x: set %08x cleared %08x\n", reg, ones, zeros);
        // the top byte of the two base addresses always reads 1Fh
        cester_assert_uint_eq(kept[r] | (r < 2 ? 0x1f000000 : 0), ones);
        cester_assert_uint_eq((r < 2 ? 0xe0ffffff : 0xffffffff) & ~skip, zeros);
    }
)

// Loads from a 512K window with five base values. The base is cut down to a
// multiple of the size.
CESTER_MAYBE_TEST(dev0_moves, memctrl_map,
    static const uint32_t bases[5] = {0x1f000000, 0x1f100000, 0x1f0fffff, 0x1f400000, 0x1f000004};
    static const uint32_t starts[5] = {0x1f000000, 0x1f100000, 0x1f080000, 0x1f400000, 0x1f000000};
    static const uint32_t addresses[8] = {0x1f000000, 0x1f07fffc, 0x1f080000, 0x1f0ffffc, 0x1f100000, 0x1f17fffc, 0x1f400000, 0x1f47fffc};
    uint32_t size = (s_saved[2] & ~SIZE(0x1f)) | SIZE(19);
    unsigned loads = 0;
    for (unsigned b = 0; b < 5; b++) for (unsigned a = 0; a < 8; a++) {
        unsigned e = load(addresses[a], DEV0_SIZE, size, DEV0_BASE, bases[b]);
        unsigned inside = addresses[a] - starts[b] < 0x80000;
        cester_assert_uint_eq(inside ? NONE : DBE, e);
        loads += inside;
    }
    cester_assert_uint_eq(10, loads);
)

// DEV8 moves in the same way, out of the I/O area too.
CESTER_MAYBE_TEST(dev8_moves, memctrl_map,
    static const uint32_t bases[6] = {0x1f802000, 0x1f8020ff, 0x1f803000, 0x1f804000, 0x1f900000, 0x1f700000};
    static const uint32_t addresses[8] = {0x1f802000, 0x1f8020fc, 0x1f802100, 0x1f803000, 0x1f8030fc, 0x1f804000, 0x1f900000, 0x1f700000};
    uint32_t size = (s_saved[7] & ~SIZE(0x1f)) | SIZE(8);
    unsigned loads = 0;
    for (unsigned b = 0; b < 6; b++) for (unsigned a = 0; a < 8; a++) {
        unsigned e = load(addresses[a], DEV8_SIZE, size, DEV8_BASE, bases[b]);
        unsigned inside = addresses[a] - (bases[b] & ~0xffu) < 0x100;
        cester_assert_uint_eq(inside ? NONE : DBE, e);
        loads += inside;
    }
    cester_assert_uint_eq(9, loads);
)

// DEV1 has no base register, but its size field works, up to 2MB.
CESTER_MAYBE_TEST(dev1_size, memctrl_map,
    static const uint8_t sizes[3] = {0, 8, 21};
    static const uint32_t offsets[5] = {0, 4, 0xfc, 0x100, 0x1ffffc};
    unsigned loads = 0;
    for (unsigned s = 0; s < 3; s++) for (unsigned o = 0; o < 5; o++) {
        uint32_t size = (s_saved[3] & ~SIZE(0x1f)) | SIZE(sizes[s]);
        unsigned e = load(0x1fa00000 + offsets[o], DEV1_SIZE, size, DEV1_SIZE, size);
        // the word that holds the first byte is always there
        unsigned inside = offsets[o] == 0 || offsets[o] < (1u << sizes[s]);
        cester_assert_uint_eq(inside ? NONE : DBE, e);
        loads += inside;
    }
    cester_assert_uint_eq(1 + 3 + 5, loads);
)

// 1F801E80h-1F801FFFh: reads give ones, stores of any width do nothing. The
// SPU timings hold there and in all of 1F801C00h-1F801FFFh.
CESTER_MAYBE_TEST(spu_region_end, memctrl_map,
    unsigned ones = 0;
    for (uint32_t a = 0xbf801e80; a < 0xbf802000; a += 4) ones += R32(a) == 0xffffffff;
    cester_assert_uint_eq(96, ones);
    uint16_t control = R16(0xbf801daa);
    for (uint32_t a = 0xbf801e80; a < 0xbf802000; a += 4) {
        R32(a) = 0x12345678;
        R16(a) = 0;
        R16(a + 2) = 0x5a5a;
        *(volatile uint8_t *)a = 0;
    }
    ones = 0;
    for (uint32_t a = 0xbf801e80; a < 0xbf802000; a += 4) ones += R32(a) == 0xffffffff;
    uint16_t controlAfter = R16(0xbf801daa);
    cester_assert_uint_eq(96, ones);
    cester_assert_uint_eq(control, controlAfter);

    static const uint32_t addresses[5] = {0xbf801c00, 0xbf801dfc, 0xbf801e00, 0xbf801ffc, 0xbf801130};
    static const uint32_t delays[2] = {0x200931e1, 0x20093181};
    static uint32_t cycles[5][2];
    R16(0xbf801124) = 0;
    for (unsigned a = 0; a < 5; a++) for (unsigned d = 0; d < 2; d++) {
        begin();
        s_trap.in[0] = addresses[a];
        s_trap.in[1] = 0xbf801120;
        op(OP_LW(V0, 0, A1));
        op(OP_NOP);
        for (unsigned i = 0; i < 32; i++) op(OP_I(0x25, A0, V1, 0));  // lhu
        op(OP_LW(T0 + 2, 0, A1));
        op(OP_NOP);
        R32(DEV4_SIZE) = delays[d];
        unsigned e = run(KSEG0);
        restore();
        cester_assert_uint_eq(NONE, e);
        cycles[a][d] = (s_trap.regs[T0 + 2] - s_trap.regs[V0]) & 0xffff;
    }
    for (unsigned a = 0; a < 5; a++) {
        ramsyscall_printf("  32 x lhu from %08x: %d and %d cycles\n", addresses[a], cycles[a][0], cycles[a][1]);
        // 6 cycles less in the Read Delay field, but not at the timer
        cester_assert_uint_eq(a == 4 ? 0 : 6 * 32, cycles[a][0] - cycles[a][1]);
        if (a < 4) cester_assert_uint_eq(cycles[0][0], cycles[a][0]);
    }
)

// The I/O addresses that hold nothing, and the upper halves of the 16-bit
// registers in this area, give what was on the internal bus last. For uncached
// code that is an opcode behind the load. For cached code it is the address of
// the load itself, or the word an earlier load brought in.
CESTER_MAYBE_TEST(reads_without_a_register, memctrl_map,
    static const uint32_t onDie[8] = {0x1f80110c, 0x1f80111c, 0x1f80112c, 0x1f801130, 0x1f801134, 0x1f801138, 0x1f80113c, 0x1f801820};
    static const uint32_t control[10] = {0xfffe0000, 0xfffe0004, 0xfffe0010, 0xfffe001c, 0xfffe0100, 0xfffe0110, 0xfffe012c, 0xfffe0134, 0xfffe0138, 0xfffe013c};
    static const uint32_t halves[5] = {0x1f801070, 0x1f801074, 0x1f801104, 0x1f801118, 0x1f801128};
    const uint32_t lw = OP_LW(V0, 0, A0);
    for (unsigned i = 0; i < 18; i++) {
        uint32_t address = i < 8 ? onDie[i] : control[i - 8];
        uint32_t behind = i < 8 ? 0x34005002 : 0x34005001;
        unsigned e = readBus(lw, address, UNCACHED);
        cester_assert_uint_eq(NONE, e);
        cester_assert_uint_eq(behind, s_read);
        readBus(lw, address, ICACHE_OFF);
        cester_assert_uint_eq(behind, s_read);
        readBus(lw, address, CACHED);
        cester_assert_uint_eq(address, s_read);
        readBus(lw, address, CACHED_AFTER_LOAD);
        cester_assert_uint_eq(0xc0de1234, s_read);
    }
    for (unsigned i = 0; i < 5; i++) {
        readBus(lw, halves[i], UNCACHED);
        cester_assert_uint_eq(0x3400, s_read >> 16);
        readBus(lw, halves[i], CACHED);
        cester_assert_uint_eq(halves[i] >> 16, s_read >> 16);
        readBus(lw, halves[i], CACHED_AFTER_LOAD);
        cester_assert_uint_eq(0xc0de, s_read >> 16);
    }
)

// Stores to those words change no register. A store to the upper half of a
// 16-bit register does reach the register, and writes 0 to it.
CESTER_MAYBE_TEST(stores_without_a_register, memctrl_map,
    static const uint32_t targets[13] = {0xbf80110c, 0xbf80111c, 0xbf80112c, 0xbf801130, 0xbf80113c, 0xfffe0000, 0xfffe0010,
                                         0xfffe001c, 0xfffe0100, 0xfffe012c, 0xfffe0134, 0xfffe0138, 0xfffe013c};
    static const uint32_t values[3] = {0xffffffff, 0x00000000, 0x12345678};
    static uint32_t before[20], after[20];
    uint16_t targetBefore[3];
    uint16_t targetAfter[3];
    uint16_t targetOld[3];
    for (unsigned t = 0; t < 3; t++) targetOld[t] = R16(0xbf801108 + 16 * t);
    for (unsigned t = 0; t < 3; t++) R16(0xbf801108 + 16 * t) = 0x155 * (t + 1);
    for (unsigned pass = 0; pass < 2; pass++) {
        uint32_t * out = pass ? after : before;
        for (unsigned i = 0; i < 9; i++) out[i] = R32(DEV0_BASE + 4 * i);
        out[9] = R32(0xfffe0130);
        out[10] = R32(0xbf8010f0);
        out[11] = R16(0xbf801074);
        out[12] = R16(0xbf801060);
        for (unsigned t = 0; t < 3; t++) out[13 + t] = R16(0xbf801108 + 16 * t);
        for (unsigned t = 0; t < 3; t++) out[16 + t] = R16(0xbf801104 + 16 * t) & 0x3ff;
        if (pass) break;
        for (unsigned i = 0; i < 13; i++) for (unsigned v = 0; v < 3; v++) {
            R32(targets[i]) = values[v];
            __asm__ volatile("sh %0, 0(%1)\nsh %0, 2(%1)\nsb %0, 1(%1)\nsb %0, 3(%1)" : : "r"(values[v]), "r"(targets[i]));
        }
    }
    for (unsigned i = 0; i < 19; i++) cester_assert_uint_eq(before[i], after[i]);
    cester_assert_uint_eq(0x155, after[13]);
    for (unsigned t = 0; t < 3; t++) {
        uint32_t reg = 0xbf801108 + 16 * t;
        targetBefore[t] = R16(reg);
        __asm__ volatile("sh %0, 2(%1)" : : "r"(0xffffffff), "r"(reg));
        targetAfter[t] = R16(reg);
        R16(reg) = targetOld[t];
    }
    for (unsigned t = 0; t < 3; t++) {
        cester_assert_uint_eq(0x155 * (t + 1), targetBefore[t]);
        cester_assert_uint_eq(0, targetAfter[t]);
    }
)

// 1F801060h: a store to one of its upper bytes writes the shifted source to the
// whole register, so bits 0-7 become 0. Consoles that start with bit 3 set
// cannot read RAM without it. The others can. All of this runs from the
// i-cache, and the register is put back before anything else needs RAM.
CESTER_MAYBE_TEST(ram_size_unaligned_stores, memctrl_map,
    static const struct { uint8_t store, offset; uint16_t value, want; } arms[6] = {
        {0x2b, 0, 0, 0}, {0x28, 1, 0x000b, 0x0b00}, {0x28, 1, 0x000c, 0x0c00},
        {0x28, 2, 0x0b88, 0x0000}, {0x28, 3, 0x0b88, 0x0000}, {0x29, 2, 0x0b88, 0x0000}};
    const uint32_t old = R32(0xbf801060);
    const unsigned bit3 = (old >> 3) & 1;
    for (unsigned i = 0; i < 6; i++) {
        volatile uint32_t * ram = (volatile uint32_t *)ALIAS(s_ram, KSEG1);
        ram[0] = 0x13572468;
        (void)ram[0];
        begin();
        s_trap.in[0] = 0xbf801060;
        s_warmA0 = ALIAS(&s_ram[1], KSEG1);
        s_trap.in[1] = i ? arms[i].value : old;
        s_trap.in[2] = old;
        s_trap.in[3] = (uint32_t)ram;
        op(OP_LW(0, 0, A0));
        op(OP_NOP);
        op(OP_I(arms[i].store, A0, A1, arms[i].offset));
        op(OP_LW(V0, 0, A0));
        op(OP_NOP);
        op(OP_NOP);
        op(OP_LW(V1, 0, A3));
        op(OP_NOP);
        op(OP_NOP);
        op(OP_SW(A2, 0, A0));
        op(OP_LW(T0, 0, A0));
        op(OP_NOP);
        op(OP_NOP);
        unsigned e = run(KSEG0);
        cester_assert_uint_eq(NONE, e);
        cester_assert_uint_eq(i ? arms[i].want : old & 0xffff, s_trap.regs[V0] & 0xffff);
        cester_assert_uint_eq(old & 0xffff, s_trap.regs[T0] & 0xffff);
        if (i && bit3) {
            cester_assert_uint_ne(0x13572468, s_trap.regs[V1]);
        } else {
            cester_assert_uint_eq(0x13572468, s_trap.regs[V1]);
        }
    }
    ramsyscall_printf("  RAM_SIZE %04x, bit 3 is %d\n", old & 0xffff, bit3);
)

// The scratchpad takes every width, byte by byte, like RAM.
CESTER_TEST(scratchpad_widths, memctrl_map,
    static const uint32_t want[10] = {0xaabbccdd, 0x1122ccdd, 0xccdd3344, 0x112233dd, 0x1122dd44, 0x11dd3344, 0xdd223344,
                                      0x112233aa, 0x1122aabb, 0x11aabbcc};
    unsigned good = 0;
    for (uint32_t a = 0x1f800000; a < 0x1f800400; a += 0x7c) {
        volatile uint32_t * p = (volatile uint32_t *)a;
        uint32_t old = *p;
        ARM(0, "sw %0, 0(%1)") ARM(1, "sh %0, 0(%1)") ARM(2, "sh %0, 2(%1)")
        ARM(3, "sb %0, 0(%1)") ARM(4, "sb %0, 1(%1)") ARM(5, "sb %0, 2(%1)") ARM(6, "sb %0, 3(%1)")
        ARM(7, "swl %0, 0(%1)") ARM(8, "swl %0, 1(%1)") ARM(9, "swl %0, 2(%1)")
        *p = old;
    }
    cester_assert_uint_eq(90, good);
)
