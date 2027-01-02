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

// This one takes less than an hblank.
struct ShortCopy {
    uint32_t words[4] = {0x80000000, 0, 0, (16 << 16) | 32};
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

// --- What runs while waiting for the GPU ---

namespace {

// A single read can return a wrong value.
uint16_t countHblanks() {
    uint16_t value;
    do {
        value = COUNTERS[1].value;
    } while (value != COUNTERS[1].value);
    return value;
}

// When pumps and queued callbacks ran, in hblanks.
struct Runs {
    void add() {
        uint16_t now = countHblanks();
        uint16_t gap = now - last;
        if (count && (gap == 0)) sameHblank++;
        if (gap > longestGap) longestGap = gap;
        last = now;
        count++;
    }
    uint16_t last = 0;
    uint16_t longestGap = 0;
    unsigned count = 0;
    unsigned sameHblank = 0;
};

Runs s_runs;
unsigned s_left;

// A periodic timer with a period of 0 fires once in each pump.
template <typename F>
void checkPumps(F&& draw) {
    gpu().waitReady();
    gpu().pumpCallbacks();
    uintptr_t timer = gpu().armPeriodicTimer(0, [](uint32_t) { s_runs.add(); });
    uint16_t start = countHblanks();
    s_runs = {.last = start};
    draw();
    gpu().waitReady();
    unsigned pumps = s_runs.count;
    // The time since the last pump counts too, or since the start if there was none.
    s_runs.add();
    unsigned hblanks = uint16_t(s_runs.last - start);
    gpu().cancelTimer(timer);
    INFO(pumps, " pumps in ", hblanks, " hblanks, longest gap ", s_runs.longestGap);
    CHECK(hblanks > 20u);
    CHECK(pumps <= hblanks + 1);
    // The vblank interrupt can take the better part of a line.
    CHECK(s_runs.longestGap <= 2u);
}

void queueNext() {
    s_runs.add();
    if (--s_left) Kernel::queueCallback(queueNext);
}

}  // namespace

TEST_CASE("timers run once per hblank in a long wait for the GPU", "[gpu-wait]") {
    LiveGPU live;
    checkPumps([]() { gpu().sendPrimitive(LongCopy()); });
}

// The timer would never fire if each of them counted the time from its own start.
TEST_CASE("timers run once per hblank in a row of short waits for the GPU", "[gpu-wait]") {
    LiveGPU live;
    checkPumps([]() {
        for (unsigned i = 0; i < 200; i++) gpu().sendPrimitive(ShortCopy());
    });
}

TEST_CASE("queued callbacks do not wait for an hblank while the GPU is busy", "[gpu-wait]") {
    LiveGPU live;
    gpu().waitReady();
    gpu().pumpCallbacks();
    gpu().sendPrimitive(LongCopy());
    s_runs = {.last = countHblanks()};
    s_left = 32;
    Kernel::queueCallback(queueNext);
    gpu().waitReady();
    CHECK(s_left == 0u);
    CHECK(s_runs.sameHblank > 0u);
}

// --- Ordering tables ---

namespace {

using Table = OrderingTable<8>;

constexpr int16_t c_x = 64, c_y = 100;

// Adds 1 to the red of one pixel, so the pixel holds how many times it was drawn.
struct Marker : RawFragment<4> {
    Marker() {
        words[0] = 0xe1000420;  // Blend mode 1, B + F, and draw on displayed lines too.
        words[1] = 0x62000008;
        words[2] = (uint32_t(c_y) << 16) | c_x;
        words[3] = (1 << 16) | 1;
    }
};

// In the buffer that was current when it was drawn, so in either.
unsigned drawn() { return (LiveGPU::readPixel(c_x, c_y) & 31) + (LiveGPU::readPixel(c_x, c_y + 256) & 31); }

void resetDrawn() {
    // As in Marker: in interlaced modes, fills skip the displayed lines otherwise.
    struct DrawOnDisplayedLines {
        uint32_t word = 0xe1000400;
    };
    gpu().sendPrimitive(DrawOnDisplayedLines());
    for (int16_t y : {c_y, int16_t(c_y + 256)}) {
        Prim::FastFill fill;
        fill.rect = {.pos = {{.x = c_x, .y = y}}, .size = {{.w = 16, .h = 1}}};
        gpu().sendPrimitive(fill);
    }
}

// Each bucket links to the one before, and the first ends the list.
bool isClear(const Table& table) {
    if (table.m_table[0].head != 0xffffff) return false;
    for (unsigned i = 1; i <= 8; i++) {
        if (table.m_table[i].head != (reinterpret_cast<uintptr_t>(&table.m_table[i - 1]) & 0xffffff)) return false;
    }
    return true;
}

void upload() {
    static const uint16_t s_pixels[2] = {0, 0};
    gpu().uploadToVRAM(s_pixels, Rect{.pos = {{.x = 640, .y = 0}}, .size = {{.w = 2, .h = 1}}});
}

// Sending a table that was not cleared again may never end, so this clears it then.
bool checkCleared(const char* what, Table& table) {
    INFO(what);
    bool clear = isClear(table);
    CHECK(clear);
    if (!clear) table.clear();
    return clear;
}

void checkFrames() {
    static Table s_a, s_b;
    static Marker s_first, s_second;
    s_a.clear();
    s_b.clear();
    resetDrawn();
    LiveGPU::flip();

    // One table is sent during the frame and filled again, the other goes out with the flip.
    s_a.insert(s_first, 3);
    gpu().chain(s_a);
    gpu().sendChain();
    checkCleared("sent during the frame", s_a);
    s_b.insert(s_second, 3);
    gpu().chain(s_b);
    s_a.insert(s_first, 3);
    LiveGPU::flip();
    gpu().waitChainIdle();
    checkCleared("sent by the flip", s_b);
    CHECK(!isClear(s_a));

    // A frame without a chain, and an upload in it, leave the filled table alone.
    LiveGPU::flip();
    upload();
    CHECK(!isClear(s_a));
    s_a.clear();
    s_a.insert(s_first, 3);
    gpu().chain(s_a);
    // So does an upload between the two calls.
    upload();
    CHECK(!isClear(s_a));
    LiveGPU::flip();
    gpu().waitChainIdle();
    checkCleared("sent by the last flip", s_a);
    CHECK(drawn() == 3u);
}

}  // namespace

TEST_CASE("sendChain() clears the ordering table it sent", "[ot]") {
    LiveGPU live;
    static Table s_table;
    static Marker s_marker;
    resetDrawn();
    for (unsigned pass = 1; pass <= 2; pass++) {
        s_table.insert(s_marker, 3);
        gpu().chain(s_table);
        gpu().sendChain();
        CHECK(drawn() == pass);
        if (!checkCleared("sendChain", s_table)) break;
    }
}

TEST_CASE("an ordering table sent during a frame is not cleared in the next one", "[ot-late]") {
    LiveGPU live;
    static Table s_table;
    static Marker s_marker;
    s_table.insert(s_marker, 3);
    gpu().chain(s_table);
    gpu().sendChain();
    s_table.clear();
    LiveGPU::flip();
    resetDrawn();
    s_table.insert(s_marker, 3);
    upload();
    CHECK(!isClear(s_table));
    gpu().chain(s_table);
    gpu().sendChain();
    CHECK(drawn() == 1u);
}

TEST_CASE("ordering tables sent by sendChain() and by the flip are cleared once each", "[ot-frames]") {
    LiveGPU live;
    checkFrames();
}

TEST_CASE("ordering tables are cleared in interlaced modes too", "[ot-480i]") {
    LiveGPU live;
    gpu().reinitialize(LiveGPU::config(GPU::Interlace::INTERLACED));
    checkFrames();
    gpu().reinitialize(LiveGPU::config());
}

TEST_CASE("a chain sent from the callback of another one has its ordering table cleared", "[ot-isr]") {
    LiveGPU live;
    static Table s_a, s_b;
    static Marker s_first, s_second;
    static volatile bool s_sent;
    s_sent = false;
    resetDrawn();
    s_a.insert(s_first, 3);
    s_b.insert(s_second, 3);
    gpu().chain(s_a);
    gpu().sendChain(
        []() {
            gpu().chain(s_b);
            gpu().sendChain([]() { s_sent = true; }, DMA::FROM_ISR);
        },
        DMA::FROM_ISR);
    CHECK(waitWithoutPumping([]() { return s_sent; }));
    checkCleared("the first chain", s_a);
    checkCleared("the second chain", s_b);
    CHECK(drawn() == 2u);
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

// --- Large nodes ---

// The DMA must not send a node of more than 14 words from the list. Bit 23 of the link to it stops
// the list there, and the interrupt handler sends it.
TEST_CASE("a chain can start with a large fragment behind another one", "[gpu-large]") {
    LiveGPU live;
    static RawFragment<1> s_small, s_last;
    static RawFragment<20> s_large;
    s_small.words[0] = s_last.words[0] = 0;
    for (auto& word : s_large.words) word = 0;
    s_large.words[19] = 0xe1000555;
    s_large.head = (20 << 24) | (reinterpret_cast<uintptr_t>(&s_last) & 0xffffff);
    gpu().chain(s_small);
    gpu().chain(&s_large, &s_last);
    CHECK(s_small.head == ((1 << 24) | 0x800000 | (reinterpret_cast<uintptr_t>(&s_large) & 0x7fffff)));
    gpu().sendChain();
    gpu().waitReady();
    CHECK((Hardware::GPU::Ctrl & uint32_t(0x7ff)) == 0x555u);
}
