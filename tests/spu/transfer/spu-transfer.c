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

// The sound RAM transfer port. 1F801DA8h is a FIFO of 32 halfwords. A write to SPUCNT with transfer
// mode 1 starts emptying it, at one halfword per voice slot: 24 a sample. The DMA modes throw it away.
// SPUSTAT is put together once per sample. IRQ9 compares the transfer address all the time, at rest too.
// A stop too early after a DMA write loses its end, and a DMA read runs one FIFO ahead.

#include <stdint.h>

#include "common/hardware/counters.h"
#include "common/hardware/dma.h"
#include "common/hardware/hwregs.h"
#include "common/hardware/spu.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"
#include "tests/spu/spu-test-util.h"

#define AREA 0x40000u
#define AWAY 0x60000u
#define PARKED 0x1000u
#define SIZE 256
#define SAMPLE_CYCLES 768

#define DATA_PORT (*(volatile uint16_t *)0x1f801da8)
#define IRQ_FLAG 0x40

// clang-format off

CESTER_BODY(
static uint16_t s_area[SIZE] __attribute__((aligned(4)));
static uint16_t s_data[SIZE] __attribute__((aligned(4)));

static uint16_t now(void) { return COUNTERS[2].value; }
static void until(uint16_t from, unsigned cycles) { while ((uint16_t)(now() - from) < cycles); }
static void samples(unsigned count) { while (count--) until(now(), SAMPLE_CYCLES); }

// SPUCNT, and time for it to count.
static void control(unsigned low) {
    SPU_CTRL = 0xc000 | low;
    samples(4);
}
static void address(uint32_t a) {
    SPU_RAM_DTA = a >> 3;
    samples(2);
}
static void put(unsigned count, uint16_t first) {
    for (unsigned i = 0; i < count; i++) DATA_PORT = first + i;
}
static void startAny(uint32_t bcr, uint32_t chcr, uint16_t *buffer) {
    DMA_BARRIER();
    HW_U32(0x1f801014) = (HW_U32(0x1f801014) & 0xf0ffffff) | ((chcr & 1) ? 0x20000000 : 0x22000000);
    DMA_CTRL[DMA_SPU].MADR = (uint32_t)buffer & 0x1fffffff;
    DMA_CTRL[DMA_SPU].BCR = bcr;
    DMA_CTRL[DMA_SPU].CHCR = chcr;
}
static void start(int read, unsigned blocks, uint16_t *buffer) {
    startAny((blocks << 16) | 0x10, read ? 0x01000200 : 0x01000201, buffer);
}
static int busy(void) { return (DMA_CTRL[DMA_SPU].CHCR & 0x01000000) != 0; }
static void finish(void) {
    for (int i = 0; i < 0x100000 && busy(); i++);
    DMA_BARRIER();
}
static void dma(int read, uint32_t a, uint16_t *buffer, unsigned blocks) {
    control(0);
    address(a);
    control(read ? 0x30 : 0x20);
    start(read, blocks, buffer);
    finish();
    samples(4);
    control(0);
}

static void clear(void) {
    for (unsigned i = 0; i < SIZE; i++) s_area[i] = 0x5555;
    dma(0, AREA, s_area, SIZE / 32);
}
// How many halfwords from the given one on count up from `first`.
static unsigned landed(unsigned from, uint16_t first) {
    dma(1, AREA, s_area, SIZE / 32);
    unsigned n = 0;
    while (from + n < SIZE && s_area[from + n] == (uint16_t)(first + n)) n++;
    return n;
}
static int untouched(unsigned from, unsigned to) {
    for (unsigned i = from; i < to; i++) if (s_area[i] != 0x5555) return 0;
    return 1;
}
// Is SPUSTAT bit 6 up with the IRQ address at this unit of 8 bytes?
static int irqAt(int unit) {
    control(0);
    SPU_IRQ_ADDR = (AREA >> 3) + unit;
    samples(2);
    control(0x40);
    const int flag = (SPU_STATUS & IRQ_FLAG) != 0;
    control(0);
    return flag;
}
)

CESTER_BEFORE_ALL(transfer_tests,
    // An interrupt handler would hold up what is timed here.
    IMASK = 0;
    COUNTERS[2].mode = 0;
    DPCR |= 0x000b0000;
    SPU_CTRL = 0xc000;
    SPU_VOL_MAIN_LEFT = 0;
    SPU_VOL_MAIN_RIGHT = 0;
    SPU_REVERB_EN_LOW = 0;
    SPU_REVERB_EN_HIGH = 0;
    SPU_RAM_DTC = 4;
    // Neither the voices nor the reverb unit may raise IRQ9.
    spu_park_reverb();
    spu_park_voices(PARKED);
    for (unsigned i = 0; i < SIZE; i++) s_data[i] = 0x4400 + i;
    samples(1000);
)

CESTER_BEFORE_EACH(transfer_tests, testname, testindex,
    SPU_IRQ_ADDR = 0xe000;
    clear();
)

CESTER_TEST(fifo_holds_32, transfer_tests,
    address(AREA);
    put(40, 0x4400);
    // The address counts when the transfer starts, not when the halfwords are written.
    address(AREA + 0x80);
    put(4, 0x4600);
    control(0x10);
    control(0);
    cester_assert_uint_eq(32, landed(64, 0x4400));
    cester_assert_uint_eq(1, untouched(0, 64));
    cester_assert_uint_eq(1, untouched(96, SIZE));
)

CESTER_TEST(only_a_control_write_starts_it, transfer_tests,
    address(AREA);
    control(0x10);
    // Transfer mode 1 is on already: these wait.
    put(8, 0x4400);
    samples(8);
    control(0);
    cester_assert_uint_eq(0, landed(0, 0x4400));
    // The read above threw them away. The same mode written once more does start it.
    address(AREA);
    control(0x10);
    put(8, 0x4400);
    samples(2);
    control(0x10);
    // On from there.
    put(8, 0x4408);
    samples(2);
    control(0x10);
    control(0);
    cester_assert_uint_eq(16, landed(0, 0x4400));
)

CESTER_TEST(a_stop_does_not_stop_it, transfer_tests,
    address(AREA);
    put(32, 0x4400);
    samples(2);
    SPU_CTRL = 0xc010;
    SPU_CTRL = 0xc000;
    samples(4);
    cester_assert_uint_eq(32, landed(0, 0x4400));
)

CESTER_TEST(dma_modes_throw_the_fifo_away, transfer_tests,
    // Without the DMA mode they arrive.
    address(AREA);
    put(8, 0x4400);
    samples(2);
    control(0x10);
    control(0);
    cester_assert_uint_eq(8, landed(0, 0x4400));
    for (unsigned mode = 0x20; mode <= 0x30; mode += 0x10) {
        clear();
        address(AREA);
        put(8, 0x4400);
        samples(2);
        control(mode);
        put(8, 0x4500);
        control(0);
        address(AREA);
        control(0x10);
        control(0);
        landed(0, 0x4400);
        cester_assert_uint_eq(1, untouched(0, SIZE));
    }
)

CESTER_TEST(the_port_reads_what_was_written, transfer_tests,
    dma(0, AREA, s_data, 2);
    for (unsigned mode = 0; mode <= 0x30; mode += 0x10) {
        address(AREA);
        put(3, 0x4801);
        control(mode);
        cester_assert_uint_eq(0x4803, DATA_PORT);
        cester_assert_uint_eq(0x4803, DATA_PORT);
        cester_assert_uint_eq(AREA >> 3, SPU_RAM_DTA);
        control(0);
    }
)

CESTER_TEST(status_of_a_transfer_by_hand, transfer_tests,
    // 32 halfwords take more than a sample wherever they start, and at most three.
    for (unsigned place = 0; place < SAMPLE_CYCLES; place += 96) {
        address(AREA);
        put(32, 0x4400);
        until(now(), place);
        const uint16_t from = now();
        SPU_CTRL = 0xc010;
        while (!(SPU_STATUS & 0x400) && (uint16_t)(now() - from) < 3 * SAMPLE_CYCLES);
        const uint16_t rise = now() - from;
        while ((SPU_STATUS & 0x400) && (uint16_t)(now() - from) < 6 * SAMPLE_CYCLES);
        const uint16_t fall = now() - from;
        cester_assert_uint_lt(rise, SAMPLE_CYCLES + 100);
        cester_assert_uint_gt(fall, SAMPLE_CYCLES);
        cester_assert_uint_lt(fall, 3 * SAMPLE_CYCLES);
        cester_assert_uint_eq(0x10, SPU_STATUS & 0x7ff);
        control(0);
    }
)

CESTER_TEST(status_of_the_dma_modes, transfer_tests,
    control(0x20);
    cester_assert_uint_eq(0x2a0, SPU_STATUS & 0x7ff);
    control(0);
    cester_assert_uint_eq(0, SPU_STATUS & 0x7ff);
    // Reading asks for its DMA once the FIFO is full.
    const uint16_t from = now();
    SPU_CTRL = 0xc030;
    while ((SPU_STATUS & 0x7ff) != 0x30 && (uint16_t)(now() - from) < 6 * SAMPLE_CYCLES);
    const uint16_t mode = now() - from;
    while ((SPU_STATUS & 0x7ff) != 0x1b0 && (uint16_t)(now() - from) < 6 * SAMPLE_CYCLES);
    const uint16_t full = now() - from;
    cester_assert_uint_lt(mode, SAMPLE_CYCLES + 100);
    cester_assert_uint_gt(full, SAMPLE_CYCLES);
    cester_assert_uint_lt(full, 3 * SAMPLE_CYCLES + 100);
    control(0);
)

CESTER_TEST(dma_waits_for_the_fifo, transfer_tests,
    for (int read = 0; read < 2; read++) {
        control(0);
        address(AREA);
        control(read ? 0x30 : 0x20);
        const uint16_t from = now();
        start(read, 8, s_area);
        finish();
        const uint16_t took = now() - from;
        samples(4);
        control(0);
        // 7 more blocks of 1024 cycles, and what the bus takes.
        cester_assert_uint_gt(took, 7300);
        cester_assert_uint_lt(took, 9500);
    }
)

CESTER_TEST(an_early_stop_loses_the_end, transfer_tests,
    address(AREA);
    control(0x20);
    start(0, 2, s_data);
    finish();
    SPU_CTRL = 0xc000;
    samples(4);
    const unsigned early = landed(0, 0x4400);
    cester_assert_uint_ge(early, 32);
    cester_assert_uint_lt(early, 48);
    cester_assert_uint_eq(1, untouched(early, SIZE));

    address(AREA);
    control(0x20);
    start(0, 2, s_data);
    finish();
    const uint16_t from = now();
    while (!(SPU_STATUS & 0x80) && (uint16_t)(now() - from) < 6 * SAMPLE_CYCLES);
    SPU_CTRL = 0xc000;
    samples(4);
    cester_assert_uint_eq(64, landed(0, 0x4400));
)

CESTER_TEST(irq9_from_a_transfer_by_hand, transfer_tests,
    // 32 halfwords are units 0 to 7, and unit 8 is where the address rests.
    for (int unit = -1; unit < 11; unit++) {
        SPU_IRQ_ADDR = (AREA >> 3) + unit;
        address(AWAY);
        control(0x40);
        cester_assert_uint_eq(0, SPU_STATUS & IRQ_FLAG);
        address(AREA);
        put(32, 0x4400);
        control(0x50);
        const unsigned expected = unit >= 0 && unit <= 8 ? IRQ_FLAG : 0;
        cester_assert_uint_eq(expected, SPU_STATUS & IRQ_FLAG);
        control(0);
        cester_assert_uint_eq(0, SPU_STATUS & IRQ_FLAG);
    }
)

CESTER_TEST(irq9_from_an_address_at_rest, transfer_tests,
    address(AREA);
    cester_assert_uint_eq(1, irqAt(0));
    // Again after the acknowledge.
    cester_assert_uint_eq(1, irqAt(0));
    cester_assert_uint_eq(0, irqAt(-1));
    cester_assert_uint_eq(0, irqAt(1));
    // A DMA write leaves the address at its end.
    dma(0, AREA, s_data, 2);
    cester_assert_uint_eq(0, irqAt(15));
    cester_assert_uint_eq(1, irqAt(16));
    cester_assert_uint_eq(0, irqAt(17));
    // A read leaves it one FIFO further on.
    dma(1, AREA, s_area, 2);
    cester_assert_uint_eq(0, irqAt(16));
    cester_assert_uint_eq(0, irqAt(23));
    cester_assert_uint_eq(1, irqAt(24));
)

CESTER_TEST(a_read_leaves_the_address_ahead, transfer_tests,
    dma(1, AREA, s_area, 2);
    put(8, 0x7700);
    control(0x10);
    control(0);
    cester_assert_uint_eq(8, landed(96, 0x7700));
    cester_assert_uint_eq(1, untouched(0, 96));
)

// Sync mode 0 is one block of as many words as the FIFO takes, forced or not, and the registers stay.
CESTER_TEST(dma_burst_write, transfer_tests,
    static const uint8_t sizes[] = {1, 4, 16, 17, 32};
    for (int forced = 0; forced < 2; forced++) {
        for (unsigned i = 0; i < 5; i++) {
            clear();
            address(AREA);
            control(0x20);
            startAny(sizes[i], forced ? 0x11000001 : 0x01000001, s_data);
            finish();
            cester_assert_uint_eq((uint32_t)s_data & 0x1fffffff, DMA_CTRL[DMA_SPU].MADR);
            cester_assert_uint_eq(sizes[i], DMA_CTRL[DMA_SPU].BCR);
            cester_assert_uint_eq(1, DMA_CTRL[DMA_SPU].CHCR);
            samples(4);
            control(0);
            const unsigned count = sizes[i] > 16 ? 32 : sizes[i] * 2;
            cester_assert_uint_eq(count, landed(0, 0x4400));
            cester_assert_uint_eq(1, untouched(count, SIZE));
        }
    }
)

CESTER_TEST(dma_burst_read, transfer_tests,
    dma(0, AREA, s_data, SIZE / 32);
    for (unsigned i = 0; i < SIZE; i++) s_area[i] = 0x5555;
    address(AREA);
    control(0x30);
    startAny(20, 0x11000000, s_area);
    finish();
    cester_assert_uint_eq((uint32_t)s_area & 0x1fffffff, DMA_CTRL[DMA_SPU].MADR);
    cester_assert_uint_eq(20, DMA_CTRL[DMA_SPU].BCR);
    control(0);
    for (unsigned i = 0; i < 32; i++) cester_assert_uint_eq(0x4400 + i, s_area[i]);
    // The FIFO gives its last halfword for what it does not have.
    for (unsigned i = 32; i < 40; i++) cester_assert_uint_eq(0x441f, s_area[i]);
    cester_assert_uint_eq(1, untouched(40, SIZE));
)

CESTER_TEST(dma_chopped_burst_moves_the_registers, transfer_tests,
    address(AREA);
    control(0x20);
    startAny(16, 0x11770101, s_data);
    finish();
    cester_assert_uint_eq(((uint32_t)s_data & 0x1fffffff) + 64, DMA_CTRL[DMA_SPU].MADR);
    cester_assert_uint_eq(0, DMA_CTRL[DMA_SPU].BCR);
    samples(4);
    control(0);
    cester_assert_uint_eq(32, landed(0, 0x4400));
)

// 128 words in blocks of one: a write keeps up with the SPU's 24 halfwords a sample, a read does not.
CESTER_TEST(dma_blocks_of_one_word, transfer_tests,
    address(AREA);
    control(0x20);
    uint16_t from = now();
    startAny((128 << 16) | 1, 0x01000201, s_data);
    finish();
    const uint16_t write = now() - from;
    samples(4);
    control(0);
    cester_assert_uint_ge(write, 7700);
    cester_assert_uint_le(write, 8600);
    address(AREA);
    control(0x30);
    from = now();
    startAny((128 << 16) | 1, 0x01000200, s_area);
    finish();
    const uint16_t read = now() - from;
    control(0);
    cester_assert_uint_ge(read, 11800);
    cester_assert_uint_le(read, 12700);
    for (unsigned i = 0; i < SIZE; i++) cester_assert_uint_eq(0x4400 + i, s_area[i]);
)

// Without bit 28 a transfer waits for the SPU to ask, and for DPCR, and then goes on by itself.
CESTER_TEST(dma_waits, transfer_tests,
    static const uint32_t chcrs[] = {0x01000201, 0x01000001};
    static const uint32_t bcrs[] = {0x20010, 0x10};
    for (int i = 0; i < 2; i++) {
        for (int byChannel = 0; byChannel < 2; byChannel++) {
            clear();
            address(AREA);
            if (byChannel) {
                control(0x20);
                DPCR &= ~0x00080000;
            }
            startAny(bcrs[i], chcrs[i], s_data);
            samples(8);
            const int waits = busy();
            if (byChannel) {
                DPCR |= 0x00080000;
            } else {
                SPU_CTRL = 0xc020;
            }
            for (int n = 0; n < 100 && busy(); n++) samples(1);
            const int over = !busy();
            samples(4);
            control(0);
            cester_assert_int_eq(1, waits);
            cester_assert_int_eq(1, over);
            cester_assert_uint_eq(i ? 32 : 64, landed(0, 0x4400));
        }
    }
)

// Forced while the SPU does not ask, a block gets lost, and one read from it is all ones.
CESTER_TEST(dma_forced_without_a_request, transfer_tests,
    address(AREA);
    startAny(0x10, 0x01000001, s_data);
    samples(2);
    const int waits = busy();
    DMA_CTRL[DMA_SPU].CHCR = 0x11000001;
    samples(2);
    const int over = !busy();
    cester_assert_int_eq(1, waits);
    cester_assert_int_eq(1, over);
    dma(1, AREA, s_area, SIZE / 32);
    cester_assert_uint_eq(1, untouched(0, SIZE));
    address(AREA);
    startAny(0x10, 0x11000000, s_area);
    finish();
    for (unsigned i = 0; i < 32; i++) cester_assert_uint_eq(0xffff, s_area[i]);
    cester_assert_uint_eq(1, untouched(32, SIZE));
)

// A strobe of one cycle, 1F801014h bits 24-27 at 0, is too short for a read: FFFFh first in every block, and
// the rest one halfword late. Now and then a console gets one more wrong.
CESTER_TEST(dma_read_with_a_short_strobe, transfer_tests,
    dma(0, AREA, s_data, SIZE / 32);
    address(AREA);
    control(0x30);
    const uint32_t dev4 = HW_U32(0x1f801014);
    HW_U32(0x1f801014) = 0x200931e1;
    DMA_CTRL[DMA_SPU].MADR = (uint32_t)s_area & 0x1fffffff;
    DMA_CTRL[DMA_SPU].BCR = ((SIZE / 32) << 16) | 0x10;
    DMA_CTRL[DMA_SPU].CHCR = 0x01000200;
    finish();
    HW_U32(0x1f801014) = dev4;
    control(0);
    unsigned first = 0;
    unsigned late = 0;
    for (unsigned i = 0; i < SIZE; i++) {
        if (i % 32) {
            if (s_area[i] == 0x4400 + i - 1) late++;
        } else if (s_area[i] == 0xffff) {
            first++;
        }
    }
    cester_assert_uint_eq(SIZE / 32, first);
    cester_assert_uint_ge(late, SIZE / 32 * 28);
)

CESTER_TEST(dma_control_bits, transfer_tests,
    const uint32_t dpcr = DPCR;
    DPCR = dpcr & ~0x08888888;
    for (int i = 0; i < 6; i++) {
        const uint32_t before = DMA_CTRL[i].CHCR;
        DMA_CTRL[i].CHCR = 0xeeffffff;
        const uint32_t all = DMA_CTRL[i].CHCR;
        DMA_CTRL[i].CHCR = before & ~0x11000000;
        cester_assert_uint_eq(0x60770703, all);
    }
    DPCR = dpcr;
)
