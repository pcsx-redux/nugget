/*

MIT License

Copyright (c) 2022 PCSX-Redux authors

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

#include "psyqo/gpu.hh"

#include <EASTL/atomic.h>
#include <EASTL/functional.h>

#include "common/hardware/counters.h"
#include "common/hardware/dma.h"
#include "common/kernel/events.h"
#include "common/syscalls/syscalls.h"
#include "psyqo/hardware/cpu.hh"
#include "psyqo/kernel.hh"

psyqo::GPU::GPU() {}

void psyqo::GPU::waitReady() {
    constexpr uint32_t ready = 0x04000000;
    if ((Hardware::GPU::Ctrl & ready) == 0) waitForStatus(ready);
}

void psyqo::GPU::waitFifo() {
    constexpr uint32_t notFull = 0x02000000;
    if ((Hardware::GPU::Ctrl & notFull) == 0) waitForStatus(notFull);
}

// Not inlined, which keeps the two above as short as they can be when there is nothing to wait for.
// The GPU is often ready in less time than a pump takes, so this only pumps when there can be
// something to run: time advances with the hblanks. That has to be counted from the last pump and
// not from the start of this wait, or a row of short waits would never run a timer.
[[gnu::noinline]] void psyqo::GPU::waitForStatus(uint32_t bit) {
    do {
        bool due = (COUNTERS[1].value != m_lastHSyncCounter) || Kernel::Internal::s_callbacksQueued;
        // What the main loop runs must not run in a DMA callback.
        if (due && !Kernel::Internal::s_inDMACallback) pumpCallbacks();
    } while ((Hardware::GPU::Ctrl & bit) == 0);
}

namespace {

// GP1(06h) horizontal display range, in video-clock units relative to HSYNC.
// X1 is the canonical first visible pixel on a normal TV set; X2 spans the
// displayed pixels, one video clock per pixel times the dotclock divider.
constexpr uint32_t hDisplayRange(unsigned pixels, unsigned cyclesPerPixel) {
    constexpr uint32_t X1 = 0x260;
    uint32_t X2 = X1 + pixels * cyclesPerPixel;
    return 0x06000000 | X1 | (X2 << 12);
}

// GP1(07h) vertical display range, in scanlines relative to VSYNC, centered on
// the middle scanline (NTSC 0x88, PAL 0xa3) plus/minus half the displayed lines.
constexpr uint32_t vDisplayRange(unsigned midScanline, unsigned lines) {
    return 0x07000000 | (midScanline - lines / 2) | ((midScanline + lines / 2) << 10);
}

// GP0(A0h) takes a width or height of 0 as the maximum, so an area without
// pixels must not be sent.
constexpr bool hasNoPixels(const psyqo::Rect &rect) { return (rect.size.w == 0) || (rect.size.h == 0); }

// The BCR value for this many words, with the biggest blocks the GPU can take.
uint32_t blockControl(uint32_t words) {
    unsigned bs = 1;
    while (((words & 1) == 0) && (bs < 8)) {
        bs <<= 1;
        words >>= 1;
    }
    psyqo::Kernel::assert(words < 65536, "Transfer too big or block size too small");
    return (words << 16) | bs;
}

}  // namespace

void psyqo::GPU::reinitialize(const psyqo::GPU::Configuration &config) {
    // The reset clears the FIFO and turns DMA requests off, so let any
    // transfer in flight finish, then let the GPU drain what it was sent.
    eastl::atomic_signal_fence(eastl::memory_order_acquire);
    while (m_dmaCallback) {
        pumpCallbacks();
        eastl::atomic_signal_fence(eastl::memory_order_acquire);
    }
    while ((DMA_CTRL[DMA_GPU].CHCR & 0x01000000) != 0);
    // GPUSTAT bit 26, ready for a command, and bit 28, GP0 FIFO empty.
    while ((Hardware::GPU::Ctrl & uint32_t(0x14000000)) != uint32_t(0x14000000));
    applyConfiguration(config);
    // The reset turned the display off.
    Hardware::GPU::Ctrl = 0x03000000;
}

void psyqo::GPU::applyConfiguration(const psyqo::GPU::Configuration &config) {
    // Reset
    Hardware::GPU::Ctrl = 0;
    // FIFO polling mode
    Hardware::GPU::Ctrl = 0x04000001;
    // Display Mode
    Hardware::GPU::Ctrl = 0x08000000 | (config.config.hResolution << 0) | (config.config.vResolution << 2) |
                          (config.config.videoMode << 3) | (config.config.colorDepth << 4) |
                          (config.config.videoInterlace << 5) | (config.config.hResolutionExtended << 6);
    // Resolution: the number of displayed pixels and the video-clock cycles
    // per pixel (the GPU dotclock divider, per psx-spx).
    unsigned cyclesPerPixel = 8;
    if (config.config.hResolutionExtended == Configuration::HRE_NORMAL) {
        switch (config.config.hResolution) {
            case Configuration::HR_256:
                m_width = 256;
                cyclesPerPixel = 10;
                break;
            case Configuration::HR_320:
                m_width = 320;
                cyclesPerPixel = 8;
                break;
            case Configuration::HR_512:
                m_width = 512;
                cyclesPerPixel = 5;
                break;
            case Configuration::HR_640:
                m_width = 640;
                cyclesPerPixel = 4;
                break;
        }
    } else {
        m_width = 368;
        cyclesPerPixel = 7;
    }

    // Horizontal Range
    Hardware::GPU::Ctrl = hDisplayRange(m_width, cyclesPerPixel);

    // Vertical Range
    Hardware::GPU::Ctrl = vDisplayRange(config.config.videoMode == Configuration::VM_NTSC ? 0x88 : 0xa3, 240);

    // Display Area
    Hardware::GPU::Ctrl = 0x05000000;
    m_displayY = 0;

    m_24bits = config.config.colorDepth == Configuration::CD_24BITS;
    if (config.config.videoInterlace == Configuration::VI_ON) {
        m_interlaced = true;
        m_height = 480;
    } else {
        m_interlaced = false;
        m_height = 240;
    }

    if (config.config.videoMode == Configuration::VM_NTSC) {
        m_refreshRate = 60;
    } else {
        m_refreshRate = 50;
    }

    // The reset left a drawing area of one pixel.
    enableScissor();
}

void psyqo::GPU::initialize(const psyqo::GPU::Configuration &config) {
    COUNTERS[1].mode = 0x100;
    COUNTERS[1].value = 0;

    applyConfiguration(config);

    // Install VBlank interrupt handler
    if (Kernel::isKernelTakenOver()) {
        // In this case, psyqo's assembly code will handle the VBlank interrupt and
        // increment the frame counter. But we need to adjust the assembly code to
        // own the frame counter pointer, and that'll be done before. All we need to
        // do here is to enable the VBlank interrupt.
        Hardware::CPU::IMask.set(Hardware::CPU::IRQ::VBlank);
    } else {
        uint32_t event = Kernel::openEvent(0xf2000003, 2, EVENT_MODE_CALLBACK, [this]() {
            psyqoFrameCounter++;
            eastl::atomic_signal_fence(eastl::memory_order_release);
        });
        syscall_enableEvent(event);
        syscall_enableTimerIRQ(3);
        syscall_setTimerAutoAck(3, 1);
    }
    if (config.clearVRAM) {
        // The fill command masks its width to 10 bits and its height to 9, so a
        // single 1024x512 fill is 0x0 and draws nothing. Clear in quarters.
        Prim::FastFill ff;
        for (int16_t y = 0; y < 512; y += 256) {
            for (int16_t x = 0; x < 1024; x += 512) {
                ff.rect = Rect{x, y, 512, 256};
                sendPrimitive(ff);
            }
        }
    }
    // Enable Display
    Hardware::GPU::Ctrl = 0x03000000;
    Kernel::enableDma(Kernel::DMA::GPU);
    Kernel::enableDma(Kernel::DMA::OTC);
    Kernel::registerDmaEvent(Kernel::DMA::GPU, [this]() {
        Kernel::dmaAcquireBarrier();
        uint32_t mode = (DMA_CTRL[DMA_GPU].CHCR & 0x00000600) >> 9;
        switch (mode) {
            case 1: {  // was a normal DMA
                auto chainNext = m_chainNext;
                if (!chainNext) break;
                // We just processed a block which was too big, so now we need to send the next one
                // Loading the next header
                uint32_t head = *chainNext;
                uint32_t count = head >> 24;
                bool oversized = m_chainNextOversized;
                if (oversized) count <<= c_oversizedShift;
                if (oversized || (count > (c_chainThreshold / 4))) {
                    // next one still too big
                    head &= 0xffffff;
                    if (head == 0xffffff) {
                        m_chainNext = nullptr;
                        m_chainNextOversized = false;
                    } else {
                        m_chainNextOversized = head & 1;
                        m_chainNext = reinterpret_cast<uintptr_t *>(head & 0x7ffffc);
                    }
                    scheduleNormalDMA(reinterpret_cast<uintptr_t>(chainNext) + 4, count);
                } else {
                    // next one is small enough
                    m_chainNext = nullptr;
                    m_chainNextOversized = false;
                    scheduleChainedDMA(reinterpret_cast<uintptr_t>(chainNext));
                }
                return;
            }
            case 2: {  // was a linked DMA
                uint32_t madr = DMA_CTRL[DMA_GPU].MADR;
                if (madr != 0xffffff) {
                    // Did we get interrupted in the middle of a chain?
                    // It means we linked a node too big for the DMA engine to handle,
                    // so we need to send it manually. Bit 0 of the link we stopped on says whether
                    // that node is an oversized packet; mask it off before dereferencing, or the
                    // unaligned load faults.
                    bool oversized = madr & 1;
                    madr &= 0x7ffffc;
                    uintptr_t *next = reinterpret_cast<uintptr_t *>(madr | 0x80000000);
                    uint32_t head = *next;
                    uint32_t count = head >> 24;
                    if (oversized) count <<= c_oversizedShift;
                    head &= 0xffffff;
                    if (head == 0xffffff) {
                        m_chainNext = nullptr;
                        m_chainNextOversized = false;
                    } else {
                        m_chainNextOversized = head & 1;
                        m_chainNext = reinterpret_cast<uintptr_t *>(head & 0x7ffffc);
                    }
                    scheduleNormalDMA(madr + 4, count);
                    return;
                }
            } break;
        }
        // GPU back in Fifo polling mode
        Hardware::GPU::Ctrl = 0x04000001;
        if (m_flushCacheAfterDMA) {
            Prim::FlushCache fc;
            sendPrimitive(fc);
            m_flushCacheAfterDMA = false;
        }
        checkOTCAndTriggerCallback();
    });
    Kernel::registerDmaEvent(Kernel::DMA::OTC, [this]() {
        Kernel::dmaAcquireBarrier();
        checkOTCAndTriggerCallback();
    });
    // Enable DMA interrupt for GPU
    uint32_t dicr = Hardware::CPU::DICR;
    dicr &= 0xffffff;
    dicr |= 0x440000;
    Hardware::CPU::DICR = dicr;
}

void psyqo::GPU::checkOTCAndTriggerCallback() {
    auto &OTCs = m_OTCs[m_OTCsIndex ^ 1];
    if (!OTCs.empty()) {
        auto &otc = OTCs.front();
        DMA_CTRL[DMA_GPUOTC].MADR = uint32_t(otc.start);
        DMA_CTRL[DMA_GPUOTC].BCR = otc.count;
        OTCs.pop_front();
        Kernel::dmaReleaseBarrier();
        DMA_CTRL[DMA_GPUOTC].CHCR = 0x11000002;
    } else {
        if (m_fromISR) {
            // Detach before calling, so the callback may arm the next transfer.
            // Clearing afterwards instead makes a chained DMA trip the
            // one-transfer-at-a-time assert from inside its own completion.
            auto callback = eastl::move(m_dmaCallback);
            m_dmaCallback = nullptr;
            callback();
        } else {
            Kernel::queueCallbackFromISR(eastl::move(m_dmaCallback));
        }
        eastl::atomic_signal_fence(eastl::memory_order_release);
    }
}

void psyqo::GPU::flip() {
    do {
        pumpCallbacks();
        eastl::atomic_signal_fence(eastl::memory_order_acquire);
    } while ((m_previousFrameCount == psyqoFrameCounter) || (m_chainStatus == CHAIN_TRANSFERRING));

    auto parity = m_parity;
    parity ^= 1;
    if (!m_interlaced) {
        // Set Display Area, to the buffer which is not drawn to
        m_displayY = parity ? 0 : 256;
        Hardware::GPU::Ctrl = 0x05000000 | (m_displayY << 10);
    } else {
        // NTSC 480i alternates a 263-line and a 262-line field. GPUSTAT.31 reads 1 from line 23
        // of the 263-line field until the next vblank, and 0 everywhere else, on every GPU
        // revision. GPUSTAT.13 never sets on the first-generation GPU, so it cannot be used.
        // With GP0(E1h).10 clear the GPU skips the rows whose parity equals GPUSTAT.31 at draw
        // time, so parity 0 waits until GPUSTAT.31 reads 1, and parity 1 for the 262-line field,
        // which follows a frame where pumpCallbacks() saw GPUSTAT.31 set.
        while (1) {
            pumpCallbacks();
            eastl::atomic_signal_fence(eastl::memory_order_acquire);
            uint32_t sinceLong = psyqoFrameCounter - m_lastLongFieldFrame;
            bool bit31 = Hardware::GPU::Ctrl & uint32_t(0x80000000);
            if (parity ? (sinceLong == 1) : bit31) break;
        }
    }

    m_chainStatus = CHAIN_IDLE;
    m_parity = parity;
    m_previousFrameCount = psyqoFrameCounter;
    eastl::atomic_signal_fence(eastl::memory_order_release);

    enableScissor();
    Kernel::Internal::beginFrame();
    if (m_chainHead) {
        m_chainStatus = CHAIN_TRANSFERRING;
        eastl::atomic_signal_fence(eastl::memory_order_release);
        sendChain(
            [this]() {
                m_chainStatus = CHAIN_TRANSFERRED;
                eastl::atomic_signal_fence(eastl::memory_order_release);
            },
            DMA::FROM_ISR);
    }
}

void psyqo::GPU::disableScissor() {
    Prim::Scissor s;
    sendPrimitive(s);
}

void psyqo::GPU::enableScissor() {
    Prim::Scissor s;
    getScissor(s);
    sendPrimitive(s);
}

void psyqo::GPU::getScissor(Prim::Scissor &scissor) {
    auto parity = m_parity;
    int16_t width = m_width;
    int16_t height = m_height;
    bool firstBuffer = !parity || m_interlaced;

    scissor.start = Prim::DrawingAreaStart(Vertex{{.x = 0, .y = firstBuffer ? int16_t(0) : int16_t(256)}});
    scissor.end = Prim::DrawingAreaEnd(Vertex{{.x = width, .y = firstBuffer ? height : int16_t(256 + height)}});
    scissor.offset = Prim::DrawingOffset(Vertex{{.x = int16_t(0), .y = firstBuffer ? int16_t(0) : int16_t(256)}});
}

void psyqo::GPU::getNextScissor(Prim::Scissor &scissor) {
    auto parity = m_parity;
    int16_t width = m_width;
    int16_t height = m_height;
    // Interlaced modes draw into a single buffer at y=0.
    bool firstBuffer = !parity && !m_interlaced;

    scissor.start = Prim::DrawingAreaStart(Vertex{{.x = 0, .y = firstBuffer ? int16_t(256) : int16_t(0)}});
    scissor.end = Prim::DrawingAreaEnd(Vertex{{.x = width, .y = firstBuffer ? int16_t(256 + height) : height}});
    scissor.offset = Prim::DrawingOffset(Vertex{{.x = int16_t(0), .y = firstBuffer ? int16_t(256) : int16_t(0)}});
}

void psyqo::GPU::clear(Color bg) {
    Prim::FastFill ff;
    getClear(ff, bg);
    sendPrimitive(ff);
}

void psyqo::GPU::getClear(Prim::FastFill &ff, Color bg) const {
    int16_t width = m_width;
    int16_t height = m_height;
    bool firstBuffer = !m_parity || m_interlaced;
    ff.setColor(bg);
    ff.rect = Rect{0, firstBuffer ? int16_t(0) : int16_t(256), width, height};
}

void psyqo::GPU::getNextClear(Prim::FastFill &ff, Color bg) const {
    int16_t width = m_width;
    int16_t height = m_height;
    // Interlaced modes draw into a single buffer at y=0. The fill must not start
    // at y=256: GP0(02h) wraps past row 511, so a 480-line fill there misses rows 224-255.
    bool firstBuffer = !m_parity && !m_interlaced;
    ff.setColor(bg);
    ff.rect = Rect{0, firstBuffer ? int16_t(256) : int16_t(0), width, height};
}

void psyqo::GPU::uploadToVRAM(const uint16_t *data, Rect rect) {
    if (hasNoPixels(rect)) return;
    bool done = false;
    uploadToVRAM(
        data, rect,
        [&done]() {
            done = true;
            eastl::atomic_signal_fence(eastl::memory_order_release);
        },
        DMA::FROM_ISR);
    while (!done) {
        pumpCallbacks();
        eastl::atomic_signal_fence(eastl::memory_order_acquire);
    }
    Kernel::dmaAcquireBarrier();
}

// With nothing to send there is no interrupt to do this. The caller can be an
// interrupt handler itself, so whether interrupts are enabled has to stay as it is.
static void completeWithoutTransfer(eastl::function<void()> &&callback, psyqo::DMA::DmaCallback dmaCallback) {
    auto status = psyqo::Kernel::Internal::getCop0Status();
    psyqo::Kernel::fastEnterCriticalSection();
    if (dmaCallback == psyqo::DMA::FROM_ISR) {
        bool nested = psyqo::Kernel::Internal::s_inDMACallback;
        psyqo::Kernel::Internal::s_inDMACallback = true;
        callback();
        psyqo::Kernel::Internal::s_inDMACallback = nested;
    } else {
        psyqo::Kernel::queueCallbackFromISR(eastl::move(callback));
    }
    psyqo::Kernel::Internal::setCop0Status(status);
}

void psyqo::GPU::uploadToVRAM(const uint16_t *data, Rect region, eastl::function<void()> &&callback,
                              DMA::DmaCallback dmaCallback) {
    if (hasNoPixels(region)) {
        completeWithoutTransfer(eastl::move(callback), dmaCallback);
        return;
    }
    uintptr_t ptr = reinterpret_cast<uintptr_t>(data);
    Kernel::assert(!m_dmaCallback, "Only one GPU DMA transfer at a time is permitted");
    Kernel::assert((ptr & 3) == 0, "Unaligned DMA transfer");
    // TODO: check region bounds
    m_fromISR = dmaCallback == DMA::FROM_ISR;
    m_flushCacheAfterDMA = true;
    m_dmaCallback = eastl::move(callback);

    const uint32_t pixels = region.size.w * region.size.h;
    Kernel::assert((pixels & 1) == 0, "Odd number of pixels to transfer");
    const uint32_t bcr = blockControl(pixels / 2);

    Prim::VRAMUpload upload;
    upload.region = region;
    sendPrimitive(upload);

    // Activating VRAM DMA upload mode
    Hardware::GPU::Ctrl = 0x04000002;
    while ((Hardware::GPU::Ctrl & uint32_t(0x10000000)) == 0);
    DMA_CTRL[DMA_GPU].MADR = ptr;
    DMA_CTRL[DMA_GPU].BCR = bcr;
    Kernel::dmaReleaseBarrier();
    DMA_CTRL[DMA_GPU].CHCR = 0x01000201;
}

void psyqo::GPU::downloadFromVRAM(uint16_t *data, Rect region) {
    if (hasNoPixels(region)) return;
    bool done = false;
    downloadFromVRAM(
        data, region,
        [&done]() {
            done = true;
            eastl::atomic_signal_fence(eastl::memory_order_release);
        },
        DMA::FROM_ISR);
    while (!done) {
        pumpCallbacks();
        eastl::atomic_signal_fence(eastl::memory_order_acquire);
    }
    Kernel::dmaAcquireBarrier();
}

void psyqo::GPU::downloadFromVRAM(uint16_t *data, Rect region, eastl::function<void()> &&callback,
                                  DMA::DmaCallback dmaCallback) {
    if (hasNoPixels(region)) {
        completeWithoutTransfer(eastl::move(callback), dmaCallback);
        return;
    }
    uintptr_t ptr = reinterpret_cast<uintptr_t>(data);
    Kernel::assert(!m_dmaCallback, "Only one GPU DMA transfer at a time is permitted");
    Kernel::assert((ptr & 3) == 0, "Unaligned DMA transfer");
    m_fromISR = dmaCallback == DMA::FROM_ISR;
    m_dmaCallback = eastl::move(callback);

    const uint32_t bcr = blockControl((region.size.w * region.size.h + 1) / 2);
    Prim::VRAMDownload download;
    download.region = region;
    sendPrimitive(download);

    // GPUSTAT bit 27, pixels to read. It comes after all the drawing that is still queued.
    while ((Hardware::GPU::Ctrl & uint32_t(0x08000000)) == 0);
    // Activating VRAM DMA download mode
    Hardware::GPU::Ctrl = 0x04000003;
    DMA_CTRL[DMA_GPU].MADR = ptr;
    DMA_CTRL[DMA_GPU].BCR = bcr;
    Kernel::dmaReleaseBarrier();
    DMA_CTRL[DMA_GPU].CHCR = 0x01000200;
}

psyqo::Rect psyqo::GPU::getDisplayRegion() const {
    const int16_t width = m_24bits ? m_width * 3 / 2 : m_width;
    return Rect{0, m_displayY, width, int16_t(m_height)};
}

void psyqo::GPU::sendFragment(const uint32_t *data, size_t count) {
    bool done = false;
    if (count == 0) return;
    sendFragment(
        data, count,
        [&done]() {
            done = true;
            eastl::atomic_signal_fence(eastl::memory_order_release);
        },
        DMA::FROM_ISR);
    while (!done) {
        pumpCallbacks();
        eastl::atomic_signal_fence(eastl::memory_order_acquire);
    }
    Kernel::dmaAcquireBarrier();
}

void psyqo::GPU::sendFragment(const uint32_t *data, size_t count, eastl::function<void()> &&callback,
                              DMA::DmaCallback dmaCallback) {
    if (count == 0) {
        completeWithoutTransfer(eastl::move(callback), dmaCallback);
        return;
    }
    uintptr_t ptr = reinterpret_cast<uintptr_t>(data);
    Kernel::assert(!m_dmaCallback, "Only one GPU DMA transfer at a time is permitted");
    Kernel::assert((ptr & 3) == 0, "Unaligned DMA transfer");
    m_fromISR = dmaCallback == DMA::FROM_ISR;
    m_dmaCallback = eastl::move(callback);
    scheduleNormalDMA(ptr, count);
}

void psyqo::GPU::scheduleNormalDMA(uintptr_t data, size_t count) {
    // One word per block, paced by "FIFO not full". With GP1(04h)=2 the GPU drops
    // the request after a polygon or line command word until the command completes,
    // so a block boundary inside one of those deadlocks the transfer, and blocks
    // bigger than one word overrun the FIFO when paced by "not full".
    Kernel::assert((DMA_CTRL[DMA_GPU].CHCR & 0x01000000) == 0, "GPU DMA busy");
    Kernel::assert(count < 65536, "Transfer too big");
    uint32_t bcr = (count << 16) | 1;

    while ((Hardware::GPU::Ctrl & uint32_t(0x10000000)) == 0);
    Hardware::GPU::Ctrl = 0x04000001;
    DMA_CTRL[DMA_GPU].MADR = data;
    DMA_CTRL[DMA_GPU].BCR = bcr;
    Kernel::dmaReleaseBarrier();
    DMA_CTRL[DMA_GPU].CHCR = 0x01000201;
}

void psyqo::GPU::chain(uintptr_t *first, uintptr_t *last, size_t count) {
    bool oversized = false;
    if (count > c_maxNodeWords) {
        Kernel::assert((count & (c_oversizedGranularity - 1)) == 0,
                       "Oversized fragment size must be a multiple of 16 words");
        Kernel::assert(count <= c_maxOversizedWords, "Fragment too big to be chained");
        count >>= c_oversizedShift;
        oversized = true;
    }
    if (!m_chainHead) {
        m_chainHead = first;
        m_chainHeadOversized = oversized;
    } else {
        uint32_t tailValue = m_chainTailCount | (reinterpret_cast<uintptr_t>(first) & 0xffffff);
        // Of an already constructed chain, count is the size of the last node.
        size_t firstCount = first == last ? count : *first >> 24;
        if (oversized || (firstCount > (c_chainThreshold / 4))) {
            tailValue |= 0x00800000;
            if (oversized) tailValue |= 1;
        }
        *m_chainTail = tailValue;
    }
    m_chainTail = last;
    m_chainTailCount = count << 24;
}

void psyqo::GPU::sendChain() {
    if (!m_chainHead) return;
    bool done = false;
    sendChain(
        [&done]() {
            done = true;
            eastl::atomic_signal_fence(eastl::memory_order_release);
        },
        DMA::FROM_ISR);
    while (!done) {
        pumpCallbacks();
        eastl::atomic_signal_fence(eastl::memory_order_acquire);
    }
    Kernel::dmaAcquireBarrier();
}

void psyqo::GPU::sendChain(eastl::function<void()> &&callback, DMA::DmaCallback dmaCallback) {
    auto chainHead = m_chainHead;
    if (!chainHead) {
        completeWithoutTransfer(eastl::move(callback), dmaCallback);
        return;
    }
    uintptr_t ptr = reinterpret_cast<uintptr_t>(chainHead);
    *m_chainTail = m_chainTailCount | 0xffffff;
    Kernel::assert(!m_dmaCallback, "Only one GPU DMA transfer at a time is permitted");
    Kernel::assert((ptr & 3) == 0, "Unaligned DMA transfer");
    m_chainHead = m_chainTail = nullptr;
    m_OTCsIndex ^= 1;
    m_fromISR = dmaCallback == DMA::FROM_ISR;
    m_dmaCallback = eastl::move(callback);
    uint32_t head = *chainHead;
    uint32_t count = head >> 24;
    // The head node has no predecessor to carry its oversized flag, so chain() remembered it.
    bool oversized = m_chainHeadOversized;
    if (oversized) count <<= c_oversizedShift;
    head &= 0xffffff;
    if (oversized || (count > (c_chainThreshold / 4))) {
        if (head == 0xffffff) {
            m_chainNext = nullptr;
            m_chainNextOversized = false;
        } else {
            m_chainNextOversized = head & 1;
            m_chainNext = reinterpret_cast<uintptr_t *>(head & 0x7ffffc);
        }
        scheduleNormalDMA(ptr + 4, count);
    } else {
        scheduleChainedDMA(ptr);
    }
}

void psyqo::GPU::scheduleChainedDMA(uintptr_t head) {
    Kernel::assert((DMA_CTRL[DMA_GPU].CHCR & 0x01000000) == 0, "GPU DMA busy");
    while ((Hardware::GPU::Ctrl & uint32_t(0x10000000)) == 0);
    // Using block command mode, probably?
    Hardware::GPU::Ctrl = 0x04000002;
    DMA_CTRL[DMA_GPU].MADR = head;
    Kernel::dmaReleaseBarrier();
    DMA_CTRL[DMA_GPU].CHCR = 0x01000401;
}

bool psyqo::GPU::isChainIdle() const {
    eastl::atomic_signal_fence(eastl::memory_order_acquire);
    return m_chainStatus == CHAIN_IDLE;
}

bool psyqo::GPU::isChainTransferring() const {
    eastl::atomic_signal_fence(eastl::memory_order_acquire);
    return m_chainStatus == CHAIN_TRANSFERRING;
}

bool psyqo::GPU::isChainTransferred() const {
    eastl::atomic_signal_fence(eastl::memory_order_acquire);
    return m_chainStatus == CHAIN_TRANSFERRED;
}

uintptr_t psyqo::GPU::armTimer(uint32_t deadline, eastl::function<void(uint32_t)> &&callback) {
    m_timers.emplace_back(eastl::move(callback), deadline, 0, 0, false);
    return numberTimer();
}

uintptr_t psyqo::GPU::numberTimer() {
    m_timers.back().serial = m_nextTimerSerial++;
    return reinterpret_cast<uintptr_t>(&m_timers.back());
}

uintptr_t psyqo::GPU::armPeriodicTimer(uint32_t interval, eastl::function<void(uint32_t)> &&callback) {
    m_timers.emplace_back(eastl::move(callback), m_currentTime + interval, interval, 0, true);
    return numberTimer();
}

void psyqo::GPU::changeTimerPeriod(uintptr_t id, uint32_t period, bool reset) {
    for (auto &timer : m_timers) {
        if (reinterpret_cast<uintptr_t>(&timer) != id) continue;
        if (!timer.periodic) return;
        if (reset) {
            timer.deadline = m_currentTime + period;
            timer.pausedRemaining = period;
        } else {
            // Of the two, resumeTimer() replaces the deadline of a paused
            // timer, and pauseTimer() the remainder of a running one.
            int32_t diff = period - timer.period;
            timer.deadline += diff;
            timer.pausedRemaining += diff;
        }
        timer.period = period;
        return;
    }
}

void psyqo::GPU::pauseTimer(uintptr_t id) {
    for (auto &timer : m_timers) {
        if (reinterpret_cast<uintptr_t>(&timer) != id) continue;
        if (timer.paused) return;
        timer.paused = true;
        timer.pausedRemaining = timer.deadline - m_currentTime;
        return;
    }
}

void psyqo::GPU::resumeTimer(uintptr_t id) {
    for (auto &timer : m_timers) {
        if (reinterpret_cast<uintptr_t>(&timer) != id) continue;
        if (!timer.paused) return;
        timer.paused = false;
        timer.deadline = m_currentTime + timer.pausedRemaining;
        return;
    }
}

void psyqo::GPU::cancelTimer(uintptr_t id) {
    for (auto it = m_timers.begin(); it != m_timers.end(); ++it) {
        if (reinterpret_cast<uintptr_t>(&*it) != id) continue;
        if (it->running) {
            it->cancelled = true;
        } else {
            m_timers.erase(it);
        }
        return;
    }
}

void psyqo::GPU::pumpCallbacks() {
    uint32_t lastHSyncCounter = m_lastHSyncCounter;
    uint32_t hsyncCounter;
    // On hardware, a single read of the counter can return a wrong value. One that comes back
    // lower than the last value is then taken for a wrap and advances time by 0x10000 hblanks,
    // so keep reading until two consecutive reads agree.
    do {
        hsyncCounter = COUNTERS[1].value;
    } while (hsyncCounter != COUNTERS[1].value);
    if (hsyncCounter < lastHSyncCounter) {
        hsyncCounter += 0x10000;
    }
    // Both advance before any callback runs: one that pumps must not count these hblanks again.
    uint32_t currentTime = m_currentTime = m_currentTime + (hsyncCounter - lastHSyncCounter) * US_PER_HBLANK;
    m_lastHSyncCounter = hsyncCounter;
    // Timers armed from here on for exactly this moment wait for the next pump, so that a callback
    // which arms one for now cannot hold us here forever. Those whose deadline has passed run in
    // this pump: a callback that adds a period to its last deadline catches up.
    const uint32_t firstNewSerial = m_nextTimerSerial;
    bool done = false;
    while (!done) {
        done = true;
        for (auto it = m_timers.begin(); it != m_timers.end(); it++) {
            auto &timer = *it;
            if (timer.paused || timer.cancelled) continue;
            if ((int32_t)(timer.deadline - currentTime) > 0) continue;
            if ((timer.deadline == currentTime) && ((int32_t)(timer.serial - firstNewSerial) >= 0)) continue;
            // The callback may arm timers, cancel any of them, its own included, or pump.
            if (timer.periodic) {
                timer.deadline += timer.period;
                // The callback lives in the timer, so cancelTimer() only marks one that is running.
                timer.running++;
                timer.callback(currentTime);
                timer.running--;
                if (!timer.cancelled || timer.running) continue;
                m_timers.erase(it);
            } else {
                auto callback = eastl::move(timer.callback);
                m_timers.erase(it);
                callback(currentTime);
            }
            // The timers after this one may be gone, so start over.
            done = false;
            break;
        }
    }
    Kernel::Internal::pumpCallbacks();
    if (m_interlaced) {
        // Frame count first: a GPUSTAT.31 read of 1 is taken before the vblank that ends the
        // field, so before that vblank's IRQ moves psyqoFrameCounter.
        uint32_t frame = psyqoFrameCounter;
        eastl::atomic_signal_fence(eastl::memory_order_acquire);
        if (Hardware::GPU::Ctrl & uint32_t(0x80000000)) m_lastLongFieldFrame = frame;
    }
}

void psyqo::GPU::scheduleOTC(uintptr_t *start, uint32_t count) { m_OTCs[m_OTCsIndex].emplace_back(start, count); }

uint32_t psyqoFrameCounter = 0;

void psyqo::GPU::prepareForTakeover() {
    Kernel::queueIRQHandler(Kernel::IRQ::VBlank, []() {
        psyqoFrameCounter++;
        eastl::atomic_signal_fence(eastl::memory_order_release);
    });
}
