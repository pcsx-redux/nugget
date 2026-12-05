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

// Does an SPU RAM upload of N bytes write exactly N bytes?
//
// For each size, a window of sound RAM is filled with a filler byte by a write
// known to land, then N pattern bytes are uploaded into its middle by one of two
// arms, then the window is read back. The source buffer carries a junk byte past
// its N bytes, so anything written past the end shows up in the tail guard.
//
// Arms:
//   R  the players' former upload: one DMA of N rounded up to whole 64-byte blocks
//   X  spuUploadRAM (common/hardware/spuupload.h): whole blocks by DMA, the rest
//      through the manual-write FIFO
//
// Sizes include multiples of 64, where both arms must agree, and short tails.
//
// Exit codes: 0 every X result clean, 5 an X result lost or spilled data, 4 the
// readback control failed, so nothing else means anything.

#include <stdint.h>

#include "common/hardware/counters.h"
#include "common/hardware/dma.h"
#include "common/hardware/hwregs.h"
#include "common/hardware/pcsxhw.h"
#include "common/hardware/spu.h"
#include "common/hardware/spuupload.h"
#include "common/syscalls/syscalls.h"
#include "psyqo/application.hh"
#include "psyqo/gpu.hh"
#include "psyqo/kernel.hh"
#include "psyqo/scene.hh"

namespace {

constexpr uint32_t kGuard = 0x100;
constexpr uint32_t kSlack = 0x100;
constexpr uint32_t kBase = 0x10000;
constexpr uint32_t kMaxSize = 0x7e40;
constexpr uint32_t kMaxWindow = kGuard + kMaxSize + kGuard;
constexpr uint32_t kMaxRead = kMaxWindow + kSlack;
constexpr uint32_t kControlAddr = 0x60000;
constexpr uint32_t kControlSize = 0x800;
constexpr uint8_t kFiller = 0xa5;
constexpr uint8_t kJunk = 0x3c;
constexpr unsigned kPasses = 2;

constexpr uint32_t kSizes[] = {0x10, 0x30, 0x40, 0x50, 0x800, 0x810, 0x830, 0x7e30, 0x7e40};
constexpr unsigned kNumSizes = sizeof(kSizes) / sizeof(kSizes[0]);

uint8_t pattern(unsigned seed, uint32_t i) { return uint8_t((seed * 0x35) ^ (i * 7) ^ (i >> 3) ^ (i >> 11) ^ 1); }

alignas(4) uint8_t s_upload[kMaxSize + 64];
alignas(4) uint8_t s_filler[kMaxRead];
alignas(4) uint8_t s_readback[kMaxRead];
alignas(4) uint8_t s_control[kControlSize];

void waitStatus(uint16_t mask, uint16_t value) {
    for (unsigned i = 0; i < 0x10000 && (SPU_STATUS & mask) != value; i++);
}

void stopTransfer() {
    SPU_CTRL = SPU_CTRL & ~0x0030;
    waitStatus(0x0030, 0);
}

void spin(unsigned n) {
    volatile unsigned i;
    for (i = 0; i < n; i = i + 1);
}

// tests/spu/upload-tail's transfer with its reference wait; size is rounded up to
// whole 64-byte blocks, which is arm R.
void transfer(uint32_t spuAddress, void *buffer, uint32_t size, bool read) {
    uint16_t mode = read ? 0x0030 : 0x0020;
    stopTransfer();
    SPU_RAM_DTA = spuAddress >> 3;
    SPU_CTRL = (SPU_CTRL & ~0x0030) | mode;
    waitStatus(0x0030, mode);
    SBUS_DEV4_CTRL = (SBUS_DEV4_CTRL & 0xf0ffffff) | (read ? 0x22000000 : 0x20000000);
    DPCR = DPCR | (1 << 19);
    DMA_CTRL[DMA_SPU].MADR = reinterpret_cast<uintptr_t>(buffer);
    DMA_CTRL[DMA_SPU].BCR = (((size + 63) / 64) << 16) | 16;
    DMA_CTRL[DMA_SPU].CHCR = read ? 0x01000200 : 0x01000201;
    for (unsigned i = 0; i < 0x100000 && (DMA_CTRL[DMA_SPU].CHCR & 0x01000000); i++);
    if (!read) spin(20000);
    stopTransfer();
}

void settle() {
    uint16_t h0 = COUNTERS[1].value;
    for (unsigned i = 0; i < 0x100000 && uint16_t(COUNTERS[1].value - h0) < 4; i++);
}

struct Damage {
    unsigned bad;
    int first;
};

Damage scan(uint32_t offset, uint32_t size, unsigned seed, bool filler) {
    Damage d = {0, -1};
    for (uint32_t i = 0; i < size; i++) {
        uint8_t want = filler ? kFiller : pattern(seed, i);
        if (s_readback[offset + i] != want) {
            if (d.first < 0) d.first = i;
            d.bad++;
        }
    }
    return d;
}

bool checkControl(const char *when) {
    for (unsigned i = 0; i < kControlSize + kSlack; i++) s_readback[i] = 0;
    transfer(kControlAddr, s_readback, kControlSize + kSlack, true);
    unsigned bad = 0;
    for (uint32_t i = 0; i < kControlSize; i++) bad += s_readback[i] != s_control[i];
    ramsyscall_printf("CONTROL %s: %d bad %s\n", when, bad, bad ? "FAIL" : "PASS");
    return bad == 0;
}

class SpuUploadExact final : public psyqo::Application {
    void prepare() override;
    void createScene() override;
};

class TestScene final : public psyqo::Scene {
    void start(StartReason) override;
};

SpuUploadExact app;
TestScene scene;

// app.run() clears the BIOS exception handler queues, which removes a resident debugger's
// handler; restoring them before the exit break lets it read the verdict on hardware.
struct HandlerQueues {
    HandlerQueues() {
        m_table = *reinterpret_cast<volatile uint32_t *volatile *>(0x80000100);
        m_size = *reinterpret_cast<volatile uint32_t *>(0x80000104) / sizeof(uint32_t);
        if (m_size > 8) m_size = 8;
        for (unsigned i = 0; i < m_size; i++) m_saved[i] = m_table[i];
    }
    void restore() {
        for (unsigned i = 0; i < m_size; i++) m_table[i] = m_saved[i];
    }
    volatile uint32_t *m_table;
    unsigned m_size;
    uint32_t m_saved[8];
};
HandlerQueues s_handlerQueues;

[[noreturn]] void finish(int code) {
    pcsx_exit(code);
    psyqo::Kernel::fastEnterCriticalSection();
    s_handlerQueues.restore();
    register int a0 asm("$4") = code;
    asm volatile("break 4, 0\n" : : "r"(a0) : "memory");
    while (1);
}

}  // namespace

void SpuUploadExact::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
}

void SpuUploadExact::createScene() { pushScene(&scene); }

void TestScene::start(StartReason) {
    ramsyscall_printf("SPU upload exact\nSPUCNT=%04x SPUSTAT=%04x RAMCNT=%04x\n", SPU_CTRL, SPU_STATUS, SPU_RAM_DTC);

    for (unsigned i = 0; i < kMaxRead; i++) s_filler[i] = kFiller;
    for (unsigned i = 0; i < kControlSize; i++) s_control[i] = uint8_t(0x5c ^ (i * 11) ^ (i >> 4));
    transfer(kControlAddr, s_control, kControlSize, false);
    settle();
    if (!checkControl("start")) finish(4);

    bool exactFailed = false;
    unsigned seed = 1;
    for (unsigned pass = 0; pass < kPasses; pass++) {
        for (unsigned a = 0; a < 2; a++) {
            bool exact = a == 1;
            for (unsigned z = 0; z < kNumSizes; z++, seed++) {
                uint32_t size = kSizes[z];
                uint32_t window = kGuard + ((size + 63) & ~63u) + kGuard;
                uint32_t start = kBase - kGuard;

                transfer(start, s_filler, window, false);
                settle();
                for (uint32_t i = 0; i < size; i++) s_upload[i] = pattern(seed, i);
                for (uint32_t i = size; i < size + 64; i++) s_upload[i] = kJunk;
                if (exact) {
                    spuUploadRAM(kBase, s_upload, size);
                } else {
                    transfer(kBase, s_upload, size, false);
                }
                settle();

                for (uint32_t i = 0; i < window + kSlack; i++) s_readback[i] = 0;
                transfer(start, s_readback, window + kSlack, true);

                Damage head = scan(0, kGuard, 0, true);
                Damage body = scan(kGuard, size, seed, false);
                Damage tail = scan(kGuard + size, window - kGuard - size, 0, true);
                bool clean = head.bad == 0 && body.bad == 0 && tail.bad == 0;
                ramsyscall_printf("RES pass=%d arm=%s size=%04x bodybad=%d firstbad=%d headguard=%d tailguard=%d %s\n",
                                  pass, exact ? "X" : "R", (int)size, body.bad, body.first, head.bad, tail.bad,
                                  clean ? "clean" : "DAMAGED");
                if (exact && !clean) exactFailed = true;
            }
        }
    }

    if (!checkControl("end")) finish(4);
    ramsyscall_printf("SPU upload exact: %s\n", exactFailed ? "FAIL" : "PASS");
    finish(exactFailed ? 5 : 0);
}

int main() { return app.run(); }
