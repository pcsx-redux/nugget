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
#include "psyqo/application.hh"
#include "psyqo/gpu.hh"
#include "psyqo/kernel.hh"
#include "psyqo/task.hh"
#include "snitch_all.hpp"

using namespace psyqo;

namespace {

// Never run: the timers only need the GPU object and root counter 1.
Application s_app;
GPU& gpu() { return s_app.gpu(); }

constexpr uint32_t c_hblank = GPU::US_PER_HBLANK;

uint16_t hblanks() {
    uint16_t value;
    do {
        value = COUNTERS[1].value;
    } while (value != COUNTERS[1].value);
    return value;
}

void waitHblanks(uint16_t count) {
    uint16_t start = hblanks();
    while (uint16_t(hblanks() - start) < count);
}

// Root counter 1 counts hblanks, as GPU::initialize() sets it.
void startTimers() {
    COUNTERS[1].mode = 0x100;
    gpu().pumpCallbacks();
}

}  // namespace

TEST_CASE("a one-shot timer callback can pump", "[timers]") {
    startTimers();
    static unsigned s_fired;
    s_fired = 0;
    gpu().armTimer(gpu().now() + c_hblank, [](uint32_t) {
        s_fired++;
        if (s_fired < 4) gpu().pumpCallbacks();
    });
    waitHblanks(4);
    gpu().pumpCallbacks();
    REQUIRE(s_fired == 1u);
    gpu().pumpCallbacks();
    REQUIRE(s_fired == 1u);
}

TEST_CASE("a one-shot timer callback can cancel its own id", "[timers]") {
    startTimers();
    static unsigned s_fired, s_other;
    static uintptr_t s_id;
    s_fired = s_other = 0;
    s_id = gpu().armTimer(gpu().now() + c_hblank, [](uint32_t) {
        s_fired++;
        gpu().cancelTimer(s_id);
    });
    gpu().armTimer(gpu().now() + c_hblank, [](uint32_t) { s_other++; });
    waitHblanks(4);
    gpu().pumpCallbacks();
    gpu().pumpCallbacks();
    REQUIRE(s_fired == 1u);
    REQUIRE(s_other == 1u);
}

TEST_CASE("a one-shot timer callback can arm another and cancel a third", "[timers]") {
    startTimers();
    static unsigned s_first, s_armed, s_cancelled;
    static uintptr_t s_third;
    s_first = s_armed = s_cancelled = 0;
    gpu().armTimer(gpu().now() + c_hblank, [](uint32_t) {
        s_first++;
        gpu().cancelTimer(s_third);
        gpu().armTimer(gpu().now(), [](uint32_t) { s_armed++; });
    });
    s_third = gpu().armTimer(gpu().now() + c_hblank, [](uint32_t) { s_cancelled++; });
    waitHblanks(4);
    gpu().pumpCallbacks();
    gpu().pumpCallbacks();
    REQUIRE(s_first == 1u);
    REQUIRE(s_armed == 1u);
    REQUIRE(s_cancelled == 0u);
}

TEST_CASE("a periodic timer callback can cancel itself", "[timers]") {
    startTimers();
    static unsigned s_fired, s_other, s_rearmed, s_seen;
    static uintptr_t s_id;
    s_fired = s_other = s_rearmed = s_seen = 0;
    unsigned capture = 0x1234;
    s_id = gpu().armPeriodicTimer(c_hblank, [capture](uint32_t) {
        s_fired++;
        gpu().cancelTimer(s_id);
        gpu().armTimer(gpu().now() + c_hblank, [](uint32_t) { s_rearmed++; });
        // The timer armed above must not have taken this callback's storage.
        s_seen = capture;
    });
    gpu().armTimer(gpu().now() + c_hblank, [](uint32_t) { s_other++; });
    for (unsigned i = 0; i < 3; i++) {
        waitHblanks(4);
        gpu().pumpCallbacks();
    }
    REQUIRE(s_fired == 1u);
    REQUIRE(s_other == 1u);
    REQUIRE(s_rearmed == 1u);
    REQUIRE(s_seen == 0x1234u);
}

TEST_CASE("now() counts each hblank once when a callback pumps", "[timers]") {
    startTimers();
    static uint32_t s_outer, s_nested;
    gpu().armTimer(gpu().now() + c_hblank, [](uint32_t now) {
        s_outer = now;
        gpu().pumpCallbacks();
        s_nested = gpu().now();
    });
    waitHblanks(200);
    gpu().pumpCallbacks();
    REQUIRE(s_nested - s_outer < 100 * c_hblank);
}

TEST_CASE("a periodic timer callback that pumps fires once per period", "[timers]") {
    startTimers();
    static unsigned s_fired;
    s_fired = 0;
    auto id = gpu().armPeriodicTimer(200 * c_hblank, [](uint32_t) {
        s_fired++;
        if (s_fired < 4) gpu().pumpCallbacks();
    });
    waitHblanks(250);
    gpu().pumpCallbacks();
    gpu().cancelTimer(id);
    REQUIRE(s_fired == 1u);
}

TEST_CASE("changeTimerPeriod with reset restarts the same period", "[timers]") {
    startTimers();
    static unsigned s_fired;
    s_fired = 0;
    auto id = gpu().armPeriodicTimer(300 * c_hblank, [](uint32_t) { s_fired++; });
    waitHblanks(200);
    gpu().pumpCallbacks();
    gpu().changeTimerPeriod(id, 300 * c_hblank, true);
    waitHblanks(200);
    gpu().pumpCallbacks();
    unsigned early = s_fired;
    waitHblanks(200);
    gpu().pumpCallbacks();
    gpu().cancelTimer(id);
    REQUIRE(early == 0u);
    REQUIRE(s_fired == 1u);
}

TEST_CASE("changeTimerPeriod applies to a paused timer", "[timers]") {
    startTimers();
    static unsigned s_reset, s_shorter, s_same;
    s_reset = s_shorter = s_same = 0;
    auto reset = gpu().armPeriodicTimer(2000 * c_hblank, [](uint32_t) { s_reset++; });
    auto shorter = gpu().armPeriodicTimer(2000 * c_hblank, [](uint32_t) { s_shorter++; });
    auto same = gpu().armPeriodicTimer(2000 * c_hblank, [](uint32_t) { s_same++; });
    gpu().pauseTimer(reset);
    gpu().pauseTimer(shorter);
    gpu().pauseTimer(same);
    gpu().changeTimerPeriod(reset, 100 * c_hblank, true);
    gpu().changeTimerPeriod(shorter, 100 * c_hblank);
    waitHblanks(150);
    gpu().pumpCallbacks();
    unsigned whilePaused = s_reset + s_shorter + s_same;
    gpu().resumeTimer(reset);
    gpu().resumeTimer(shorter);
    gpu().resumeTimer(same);
    gpu().pumpCallbacks();
    unsigned onResume = s_reset + s_shorter + s_same;
    waitHblanks(150);
    gpu().pumpCallbacks();
    gpu().cancelTimer(reset);
    gpu().cancelTimer(shorter);
    gpu().cancelTimer(same);
    REQUIRE(whilePaused == 0u);
    REQUIRE(onResume == 0u);
    REQUIRE(s_reset == 1u);
    REQUIRE(s_shorter == 1u);
    REQUIRE(s_same == 0u);
}

TEST_CASE("a timer armed for now by a timer callback fires in the next pump", "[timers-rearm]") {
    startTimers();
    static unsigned s_fired;
    static void (*s_arm)();
    s_fired = 0;
    s_arm = []() {
        // Bounded, as a pump that runs them all would never return.
        gpu().armTimer(gpu().now(), [](uint32_t) {
            if (++s_fired < 100) s_arm();
        });
    };
    s_arm();
    for (unsigned i = 1; i <= 3; i++) {
        gpu().pumpCallbacks();
        CHECK(s_fired == i);
    }
    while (s_fired < 100) gpu().pumpCallbacks();
}

// A clock made of single-use timers, each at the deadline of the last one plus a period.
TEST_CASE("late single-use timers on absolute deadlines catch up in one pump", "[timers-rearm]") {
    startTimers();
    static constexpr uint32_t c_period = 10 * c_hblank;
    static unsigned s_ticks;
    static uint32_t s_next;
    static bool s_stop;
    static void (*s_arm)();
    s_ticks = 0;
    s_stop = false;
    s_next = gpu().now() + c_period;
    s_arm = []() {
        gpu().armTimer(s_next, [](uint32_t) {
            if (s_stop) return;
            s_ticks++;
            s_next += c_period;
            s_arm();
        });
    };
    s_arm();
    for (unsigned i = 1; i <= 5; i++) {
        waitHblanks(200);
        gpu().pumpCallbacks();
        CHECK(s_ticks >= i * 20 - 1);
        CHECK(int32_t(s_next - gpu().now()) >= 0);
    }
    s_stop = true;
    waitHblanks(20);
    gpu().pumpCallbacks();
}

// A blocking call in the callback pumps until the timer it armed fires.
TEST_CASE("a timer armed for now fires when the callback that armed it pumps", "[timers-rearm]") {
    startTimers();
    static bool s_inner, s_seen;
    s_inner = s_seen = false;
    gpu().armTimer(gpu().now(), [](uint32_t) {
        gpu().armTimer(gpu().now(), [](uint32_t) { s_inner = true; });
        gpu().pumpCallbacks();
        s_seen = s_inner;
    });
    gpu().pumpCallbacks();
    CHECK(s_seen);
}

TEST_CASE("a queue with a delay of nothing does not hold the main loop", "[timers-rearm]") {
    startTimers();
    static unsigned s_runs;
    static TaskQueue s_queue;
    s_runs = 0;
    s_queue.startWith(TaskQueue::DelayedTask(0, gpu())).finally([](auto queue) {
        if (++s_runs < 100) queue->run();
    });
    s_queue.run();
    gpu().pumpCallbacks();
    CHECK(s_runs == 1u);
    while (s_runs < 100) gpu().pumpCallbacks();
}

TEST_CASE("a late periodic timer catches up one period per pump", "[timers]") {
    startTimers();
    static unsigned s_fired;
    s_fired = 0;
    auto id = gpu().armPeriodicTimer(100 * c_hblank, [](uint32_t) { s_fired++; });
    waitHblanks(350);
    for (unsigned i = 1; i <= 3; i++) {
        gpu().pumpCallbacks();
        CHECK(s_fired == i);
    }
    gpu().cancelTimer(id);
}

// Nothing may reach the GPU: the callback comes from the main loop queue.
TEST_CASE("uploading an area without pixels only runs the callback", "[upload]") {
    static unsigned s_done;
    s_done = 0;
    static const uint16_t s_pixels[2] = {0, 0};
    for (Vertex size : {Vertex{{.w = 0, .h = 5}}, Vertex{{.w = 5, .h = 0}}}) {
        Rect area = {.pos = {{.x = 0, .y = 0}}, .size = size};
        gpu().uploadToVRAM(s_pixels, area, []() { s_done++; }, DMA::FROM_MAIN_LOOP);
    }
    gpu().pumpCallbacks();
    REQUIRE(s_done == 2u);
}

// --- Transfers of nothing ---

namespace {

unsigned s_called;
uint32_t s_status;

void recordCall() {
    s_called++;
    s_status = Kernel::Internal::getCop0Status();
}

template <typename Send>
void checkNothingSent(const char* name, Send&& send) {
    INFO(name);
    startTimers();
    Kernel::fastLeaveCriticalSection();
    uint32_t before = Kernel::Internal::getCop0Status();

    s_called = 0;
    send(DMA::FROM_MAIN_LOOP);
    REQUIRE(Kernel::Internal::getCop0Status() == before);
    REQUIRE(s_called == 0u);
    gpu().pumpCallbacks();
    REQUIRE(s_called == 1u);
    gpu().pumpCallbacks();
    REQUIRE(s_called == 1u);

    s_called = 0;
    send(DMA::FROM_ISR);
    REQUIRE(Kernel::Internal::getCop0Status() == before);
    REQUIRE(s_called == 1u);
    REQUIRE((s_status & 1) == 0u);

    // As from an interrupt handler: interrupts have to stay disabled.
    s_called = 0;
    Kernel::fastEnterCriticalSection();
    send(DMA::FROM_MAIN_LOOP);
    uint32_t afterQueueing = Kernel::Internal::getCop0Status();
    send(DMA::FROM_ISR);
    uint32_t afterCalling = Kernel::Internal::getCop0Status();
    Kernel::Internal::setCop0Status(before);
    REQUIRE((afterQueueing & 1) == 0u);
    REQUIRE((afterCalling & 1) == 0u);
    REQUIRE(s_called == 1u);
    gpu().pumpCallbacks();
    REQUIRE(s_called == 2u);
}

}  // namespace

TEST_CASE("sendChain() without anything chained returns", "[nothing]") {
    // Overwritten when the end of a chain goes to a null pointer.
    volatile uint32_t* zero = nullptr;
    asm("" : "+r"(zero));
    uint32_t before = *zero;
    gpu().sendChain();
    REQUIRE(*zero == before);
}

TEST_CASE("transfers of nothing call their callback", "[nothing]") {
    checkNothingSent("sendChain", [](DMA::DmaCallback from) { gpu().sendChain(recordCall, from); });
    checkNothingSent("uploadToVRAM", [](DMA::DmaCallback from) {
        gpu().uploadToVRAM(nullptr, Rect{.pos = {{.x = 0, .y = 0}}, .size = {{.w = 0, .h = 16}}}, recordCall, from);
    });
    checkNothingSent("downloadFromVRAM", [](DMA::DmaCallback from) {
        gpu().downloadFromVRAM(nullptr, Rect{.pos = {{.x = 0, .y = 0}}, .size = {{.w = 16, .h = 0}}}, recordCall, from);
    });
}
