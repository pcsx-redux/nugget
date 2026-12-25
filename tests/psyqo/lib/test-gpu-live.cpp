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

#include "common/hardware/counters.h"
#include "live-gpu.hh"
#include "psyqo/fragments.hh"
#include "psyqo/ordering-table.hh"
#include "psyqo/primitives/misc.hh"
#include "psyqo/primitives/rectangles.hh"
#include "psyqo/spu.hh"
#include "snitch_all.hpp"

using namespace psyqo;

namespace {

GPU& gpu() { return LiveGPU::gpu(); }

template <size_t N>
struct RawFragment : Fragments::ChainEntry {
    constexpr size_t getActualFragmentSize() const { return N; }
    uint32_t words[N];
};

// Root counter 1 counts hblanks.
template <typename F>
bool waitWithoutPumping(F&& done) {
    uint16_t start = COUNTERS[1].value;
    while (!done()) {
        if (uint16_t(COUNTERS[1].value - start) > 10000) return false;
    }
    return true;
}

}  // namespace

// --- What runs in the interrupt ---

namespace {

// Copies the VRAM onto itself, which takes the GPU more than a frame. GPUSTAT.26 reads 0 meanwhile.
struct LongCopy {
    uint32_t words[4] = {0x80000000, 0, 0, (511 << 16) | 1023};
};

volatile bool s_done;
volatile bool s_wasBusy;
volatile unsigned s_ran;
volatile unsigned s_ranInInterrupt;

void record() {
    s_ran = s_ran + 1;
    if (LiveGPU::inInterrupt()) s_ranInInterrupt = s_ranInInterrupt + 1;
}

void startUpload() {
    static const uint16_t s_pixels[2] = {0, 0};
    // Long enough for the timer to be due.
    uint16_t start = COUNTERS[1].value;
    while (uint16_t(COUNTERS[1].value - start) < 4);
    s_wasBusy = (Hardware::GPU::Ctrl & uint32_t(0x04000000)) == 0;
    gpu().uploadToVRAM(
        s_pixels, Rect{.pos = {{.x = 640, .y = 0}}, .size = {{.w = 2, .h = 1}}}, []() { s_done = true; },
        DMA::FROM_ISR);
}

template <typename F>
void checkMainLoopOnly(F&& start) {
    s_done = s_wasBusy = false;
    s_ran = s_ranInInterrupt = 0;
    gpu().pumpCallbacks();
    gpu().armTimer(gpu().now() + GPU::US_PER_HBLANK, [](uint32_t) { record(); });
    Kernel::queueCallback(record);
    start();
    bool done = waitWithoutPumping([]() { return s_done; });
    gpu().pumpCallbacks();
    CHECK(done);
    CHECK(s_wasBusy);
    CHECK(s_ran == 2u);
    CHECK(s_ranInInterrupt == 0u);
}

}  // namespace

TEST_CASE("an upload started from the callback of a chain runs no timer in the interrupt", "[gpu-isr]") {
    LiveGPU live;
    static Fragments::SimpleFragment<LongCopy> s_copy;
    checkMainLoopOnly([]() {
        gpu().chain(s_copy);
        gpu().sendChain(startUpload, DMA::FROM_ISR);
    });
}

TEST_CASE("an upload started from the callback of an SPU transfer runs no timer in the interrupt", "[gpu-isr-spu]") {
    LiveGPU live;
    static SPU s_spu;
    static bool s_initialized = false;
    alignas(4) static const uint8_t s_block[SPU::ADPCM_BLOCK_SIZE] = {};
    if (!s_initialized) s_spu.initAsync();
    s_initialized = true;
    checkMainLoopOnly([]() {
        gpu().sendPrimitive(LongCopy());
        s_spu.dmaWrite(0x2000, s_block, sizeof(s_block), startUpload, DMA::FROM_ISR);
    });
}

TEST_CASE("an upload started from the callback of an empty chain runs no timer there", "[gpu-isr-empty]") {
    LiveGPU live;
    checkMainLoopOnly([]() {
        gpu().sendPrimitive(LongCopy());
        gpu().sendChain(startUpload, DMA::FROM_ISR);
    });
}

// --- Drawing without a flip ---

TEST_CASE("primitives are drawn right after initialize()", "[gpu-area]") {
    LiveGPU live;
    CHECK(LiveGPU::s_firstPixel == 0x7c00);
}

TEST_CASE("primitives are drawn right after reinitialize()", "[gpu-area]") {
    LiveGPU live;
    // Both buffers.
    for (unsigned i = 0; i < 2; i++) {
        const int16_t y = gpu().getParity() ? 256 : 0;
        Prim::FastFill fill;
        fill.rect = {.pos = {{.x = 32, .y = int16_t(y + 60)}}, .size = {{.w = 16, .h = 4}}};
        gpu().sendPrimitive(fill);
        gpu().reinitialize(LiveGPU::config());
        Prim::Rectangle rectangle(Color{{.r = 0, .g = 0xf8, .b = 0}});
        rectangle.position = {{.x = 40, .y = 60}};
        rectangle.size = {{.w = 4, .h = 4}};
        gpu().sendPrimitive(rectangle);
        CHECK(LiveGPU::readPixel(41, y + 61) == 0x03e0);
        LiveGPU::flip();
    }
}
