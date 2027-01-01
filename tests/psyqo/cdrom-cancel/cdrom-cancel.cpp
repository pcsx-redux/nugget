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

// CDRomDevice::cancel(), and the reset() that follows it. Each case sends a
// command, cancels it some time later, and then resets the drive and uses it.
// The drive is a working one, so the answers it still owes arrive, at whatever
// point of the reset they come.
//
// This runs on a console too, with any disc or none: what needs a disc the
// drive reads is skipped without one, and says so.

#include <stdint.h>

#include "common/hardware/counters.h"
#include "common/hardware/pcsxhw.h"
#include "common/kernel/events.h"
#include "common/kernel/pcdrv.h"
#include "common/syscalls/syscalls.h"
#include "psyqo/application.hh"
#include "psyqo/cdrom-device.hh"
#include "psyqo/coroutine.hh"
#include "psyqo/gpu.hh"
#include "psyqo/hardware/cpu.hh"
#include "psyqo/kernel.hh"
#include "psyqo/scene.hh"

namespace {

using namespace psyqo::timer_literals;
using psyqo::Hardware::CPU::IMask;
using psyqo::Hardware::CPU::IRQ;

class CancelTest final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::CDRomDevice m_cdrom;
};

// What an action's callback was called with.
struct Calls {
    unsigned yes = 0;
    unsigned no = 0;
    void operator()(bool success) { success ? yes++ : no++; }
};

class TestScene final : public psyqo::Scene {
    void start(StartReason) override;
    psyqo::Coroutine<> run();
    psyqo::Coroutine<bool> recover();
    psyqo::Coroutine<bool> read(unsigned count, uint32_t* sum);
    psyqo::Coroutine<> seekEndsInReset();
    psyqo::Coroutine<> nothingInProgress();
    psyqo::Coroutine<> alreadyComplete();
    psyqo::Coroutine<> fromCallbacks();
    psyqo::Coroutine<> silentDrive();
    psyqo::Coroutine<> pollingTimer();
    psyqo::Coroutine<> wakeOfBlockingAction();
    psyqo::Coroutine<> blockingAction();
    psyqo::Coroutine<> taskQueue();
    psyqo::Coroutine<> location();
    psyqo::Coroutine<> straySectors();
    template <typename Start>
    psyqo::Coroutine<> cancelAt(const char* name, Start start, unsigned rounds);
    template <typename Start>
    psyqo::Coroutine<> cancelFinely(const char* name, Start start, unsigned rounds);

    psyqo::Coroutine<> m_coroutine;
    bool m_disc = false;
    uint32_t m_sum = 0;
    unsigned m_resets = 0;
    unsigned m_retries = 0;
};

CancelTest app;
TestScene scene;

constexpr unsigned SECTORS = 8;
alignas(4) uint8_t s_buffer[2048 * SECTORS];

unsigned s_failures = 0;
volatile unsigned s_interrupts = 0;

// psyqo's startup clears the BIOS exception handler queues, which unhooks a
// resident debugger. They are saved before main, and put back at exit.
struct HandlerQueues {
    HandlerQueues() {
        m_table = *reinterpret_cast<volatile uint32_t* volatile*>(0x80000100);
        m_size = *reinterpret_cast<volatile uint32_t*>(0x80000104) / sizeof(uint32_t);
        if (m_size > 8) m_size = 8;
        for (unsigned i = 0; i < m_size; i++) m_saved[i] = m_table[i];
    }
    void restore() {
        for (unsigned i = 0; i < m_size; i++) m_table[i] = m_saved[i];
    }
    volatile uint32_t* m_table;
    unsigned m_size;
    uint32_t m_saved[8];
};
HandlerQueues s_handlerQueues;

[[noreturn]] void finish(int code) {
    pcsx_exit(code);
    psyqo::Kernel::fastEnterCriticalSection();
    s_handlerQueues.restore();
    PCexitBreak(code);
    while (1);
}

void check(const char* name, bool ok, unsigned value) {
    ramsyscall_printf("%-44s %5d  %s\n", name, value, ok ? "PASS" : "FAIL");
    if (!ok) s_failures++;
}

// What goes wrong when the old command completes in the very millisecond the drive
// takes the reset. The steps aim at that, and on consoles it happened in up to 5
// of 64 rounds, so an eighth is let through there. In the emulator it never does.
void checkRare(const char* name, unsigned count, unsigned rounds) {
    check(name, count <= (pcsx_present() ? 0 : rounds / 8), count);
}

// Lets the interrupts work and nothing else: no callback runs meanwhile.
void spin(uint32_t us) {
    uint32_t lines = us / 64;
    uint16_t last = COUNTERS[1].value;
    while (lines) {
        const uint16_t now = COUNTERS[1].value;
        if (now == last) continue;
        last = now;
        lines--;
    }
}

// Cancels what is in progress once the time is over, for as long as it lives.
struct TimeLimit {
    TimeLimit(uint32_t us)
        : m_timer(app.gpu().armPeriodicTimer(us, [this](uint32_t) {
              if (app.m_cdrom.cancel()) m_over = true;
          })) {}
    ~TimeLimit() { app.gpu().cancelTimer(m_timer); }
    bool m_over = false;
    uintptr_t m_timer;
};

}  // namespace

void CancelTest::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
    m_cdrom.prepare();
    syscall_enableEvent(
        psyqo::Kernel::openEvent(EVENT_CDROM, 0x1000, EVENT_MODE_CALLBACK, []() { s_interrupts = s_interrupts + 1; }));
}

void CancelTest::createScene() { pushScene(&scene); }

void TestScene::start(StartReason) {
    m_coroutine = run();
    m_coroutine.resume();
}

// The answers of the old command can fail a reset, never hang it.
psyqo::Coroutine<bool> TestScene::recover() {
    for (unsigned i = 0; i < 5; i++) {
        bool ok;
        {
            TimeLimit limit(10_s);
            ok = co_await app.m_cdrom.reset();
            if (limit.m_over) {
                check("  a reset hung", false, i);
                co_return false;
            }
        }
        if (ok) {
            m_resets++;
            // Had the reset ended early, the drive's last answer to it would come now.
            uint8_t status = 0;
            TimeLimit limit(10_s);
            co_return co_await app.m_cdrom.getStatus(&status) && !limit.m_over;
        }
        m_retries++;
    }
    co_return false;
}

psyqo::Coroutine<bool> TestScene::read(unsigned count, uint32_t* sum) {
    for (auto& b : s_buffer) b = 0;
    TimeLimit limit(60_s);
    const bool ok = co_await app.m_cdrom.readSectorsForCoroutine(16, count, s_buffer);
    *sum = 0;
    for (unsigned i = 0; i < count * 2048; i++) *sum = *sum * 31 + s_buffer[i];
    co_return ok && !limit.m_over;
}

// The time before the cancel is spent in the interrupts only, so the later ones
// find a short command complete, with its callback still to come.
template <typename Start>
psyqo::Coroutine<> TestScene::cancelAt(const char* name, Start start, unsigned rounds) {
    static constexpr uint32_t DELAYS[] = {0, 192, 576, 1024, 1536, 2048, 3072, 5120, 10240, 25600, 80000, 300000};
    static constexpr unsigned COUNT = sizeof(DELAYS) / sizeof(DELAYS[0]);
    unsigned cancelled = 0;
    unsigned wrong = 0;
    unsigned lost = 0;
    unsigned early = 0;
    for (unsigned round = 0; round < rounds; round++) {
        const uint32_t delay = DELAYS[round % COUNT];
        // Half of the resets come right after the callback, half later.
        const bool wait = (round / COUNT) & 1;
        Calls calls;
        start([&calls](bool success) { calls(success); });
        spin(delay);
        const bool gaveUp = app.m_cdrom.cancel();
        if (app.m_cdrom.cancel()) wrong++;
        // From the main loop, not from cancel() itself.
        if (calls.yes + calls.no) early++;
        // Timers run before the completions do, and the time is stale after a spin.
        for (unsigned i = 0; (i < 50) && !app.m_cdrom.isIdle(); i++) co_await app.gpu().delay(1_ms);
        if (wait) co_await app.gpu().delay(200_ms);
        if (!app.m_cdrom.isIdle()) wrong++;
        if (calls.no) cancelled++;
        if (gaveUp && !calls.no) wrong++;
        // One callback, or the two of a playback that had started.
        if ((calls.no > 1) || (calls.yes > 1) || (calls.yes + calls.no == 0)) wrong++;
        // Nothing answers this fast.
        if ((delay == 0) && (!gaveUp || (calls.no != 1))) wrong++;
        const unsigned total = calls.yes + calls.no;
        if (!co_await recover()) lost++;
        if (m_disc && ((round % 3) == 0)) {
            uint32_t sum = 0;
            if (!co_await read(SECTORS, &sum) || (sum != m_sum)) lost++;
        }
        if (calls.yes + calls.no != total) wrong++;
    }
    ramsyscall_printf("%s: %d rounds, %d cancelled\n", name, rounds, cancelled);
    check("  the callback fires once, later", (wrong == 0) && (early == 0), wrong + early);
    check("  some were cancelled", cancelled > 0, cancelled);
    check("  the drive works again after each", lost == 0, lost);
}

// The first answers of a command and those of the reset meet within the first
// milliseconds, so this goes through them in small steps. Once a reset has reported
// success, nothing may come anymore: nothing is asked of the drive for as
// long as an Init that did not finish could take.
template <typename Start>
psyqo::Coroutine<> TestScene::cancelFinely(const char* name, Start start, unsigned rounds) {
    auto& cdrom = app.m_cdrom;
    unsigned failed = 0;
    unsigned hung = 0;
    unsigned early = 0;
    for (unsigned round = 0; (round < rounds) && !hung; round++) {
        start([](bool) {});
        spin(round * 64);
        cdrom.cancel();
        while (!cdrom.isIdle()) co_await app.gpu().delay(100);
        bool ok = false;
        for (unsigned i = 0; (i < 5) && !ok && !hung; i++) {
            TimeLimit limit(10_s);
            ok = co_await cdrom.reset();
            if (limit.m_over) hung++;
            if (!ok) failed++;
        }
        const unsigned interrupts = s_interrupts;
        co_await app.gpu().delay(150_ms);
        if (s_interrupts != interrupts) early++;
    }
    ramsyscall_printf("%s, in small steps: %d rounds\n", name, rounds);
    check("  no reset hangs", hung == 0, hung);
    checkRare("  no reset fails", failed, rounds);
    checkRare("  nothing comes after a reset", early, rounds);
}

// A seek ends on its own, long after its first answer. Here it does so around the
// moment the drive takes the reset, and that end must not count as the reset's.
psyqo::Coroutine<> TestScene::seekEndsInReset() {
    auto& cdrom = app.m_cdrom;
    constexpr unsigned ROUNDS = 24;
    uint8_t status = 0;
    psyqo::Hardware::CDRom::CDRomCommandBuffer none;
    psyqo::Hardware::CDRom::CDRomCommandBuffer location;
    location.set(0, 3, 0);
    uint32_t lines = 0;
    unsigned failed = 0;
    unsigned early = 0;
    for (unsigned round = 0; round <= ROUNDS; round++) {
        // Not a command. After its error, the device drops what nothing waits for.
        co_await cdrom.command(0x1f, none, &status);
        co_await cdrom.command(0x02, location, &status);
        cdrom.command(0x15, none, &status, [](bool) {});
        unsigned interrupts = s_interrupts;
        while (s_interrupts == interrupts);
        interrupts++;
        if (round == 0) {
            // How long it takes, up to a second.
            while ((s_interrupts == interrupts) && (lines < 15625)) {
                spin(64);
                lines++;
            }
        } else {
            // From 4 ms before that to 2 ms after it.
            const uint32_t at = lines + round * 4;
            spin(at > 62 ? (at - 62) * 64 : 0);
        }
        while (!cdrom.isIdle()) co_await app.gpu().delay(100);
        {
            TimeLimit limit(10_s);
            if (!co_await cdrom.reset()) failed++;
        }
        interrupts = s_interrupts;
        co_await app.gpu().delay(150_ms);
        if (s_interrupts != interrupts) early++;
    }
    const unsigned rounds = ROUNDS;
    ramsyscall_printf("a seek of %d us that ends in a reset: %d rounds\n", lines * 64, ROUNDS);
    checkRare("  no reset fails", failed, rounds);
    checkRare("  nothing comes after a reset", early, rounds);
}

psyqo::Coroutine<> TestScene::nothingInProgress() {
    auto& cdrom = app.m_cdrom;
    const bool gaveUp = cdrom.cancel();
    check("nothing in progress: idle", !gaveUp && cdrom.isIdle(), 0);
    Calls calls;
    uint8_t status = 0;
    cdrom.getStatus(&status, [&calls](bool success) { calls(success); });
    co_await app.gpu().delay(100_ms);
    cdrom.cancel();
    co_await app.gpu().delay(20_ms);
    check("nothing in progress: the next one works", (calls.yes == 1) && (calls.no == 0), calls.yes);
}

psyqo::Coroutine<> TestScene::alreadyComplete() {
    auto& cdrom = app.m_cdrom;
    Calls calls;
    uint8_t status = 0;
    cdrom.getStatus(&status, [&calls](bool success) { calls(success); });
    // It took 5.6 ms at most on the consoles it was measured on.
    spin(50000);
    check("already complete: not called back yet", !cdrom.isIdle() && (calls.yes + calls.no == 0), calls.yes);
    const bool gaveUp = cdrom.cancel();
    co_await app.gpu().delay(100_ms);
    check("already complete: its own result, once", !gaveUp && (calls.yes == 1) && (calls.no == 0), calls.yes);

    // Never reaches the drive, and completes from the main loop as well.
    Calls empty;
    cdrom.readSectors(16, 0, s_buffer, [&empty](bool success) { empty(success); });
    cdrom.cancel();
    co_await app.gpu().delay(20_ms);
    check("already complete: a read of no sectors", (empty.yes == 1) && (empty.no == 0), empty.yes);
}

psyqo::Coroutine<> TestScene::fromCallbacks() {
    auto& cdrom = app.m_cdrom;
    Calls calls;
    Calls second;
    cdrom.reset([&](bool success) {
        calls(success);
        // Its own action is over, so this does nothing. The next one can start here.
        cdrom.cancel();
        cdrom.reset([&second](bool success) { second(success); });
    });
    cdrom.cancel();
    {
        TimeLimit limit(10_s);
        while (second.yes + second.no == 0) co_await app.gpu().delay(1_ms);
    }
    check("from its own callback", (calls.no == 1) && (calls.yes == 0) && (second.yes + second.no == 1), second.yes);
    check("from its own callback: works after", co_await recover(), 0);

    // From the first of the two callbacks of a playback. A data disc may refuse to play.
    Calls play;
    bool started = false;
    cdrom.playCDDADisc(psyqo::MSF(150), [&](bool success) {
        play(success);
        if (success) started = true;
        cdrom.cancel();
    });
    {
        TimeLimit limit(10_s);
        while (play.no == 0) co_await app.gpu().delay(1_ms);
    }
    co_await app.gpu().delay(50_ms);
    check(started ? "from the first callback of a playback" : "a playback that does not start",
          (play.no == 1) && (play.yes == (started ? 1 : 0)), play.yes);
    check("  works after", co_await recover(), 0);
}

// The interrupt is kept from the device, which is then in the place of one whose
// drive says nothing, or acknowledges Init and never completes it.
psyqo::Coroutine<> TestScene::silentDrive() {
    auto& cdrom = app.m_cdrom;
    for (unsigned acknowledged = 0; acknowledged < 2; acknowledged++) {
        // The motor has to start again, so that Init takes more than a second with a disc.
        uint8_t status = 0;
        psyqo::Hardware::CDRom::CDRomCommandBuffer none;
        if (m_disc) {
            // Stop answers twice. After an error, here for a number that is no
            // command, the device drops the second one.
            co_await cdrom.command(0x1f, none, &status);
            co_await cdrom.command(0x08, none, &status);
        }
        co_await app.gpu().delay(1500_ms);
        Calls calls;
        cdrom.reset([&calls](bool success) { calls(success); });
        if (acknowledged) spin(6400);
        IMask.clear(IRQ::CDRom);
        psyqo::Hardware::CPU::flushWriteQueue();
        co_await app.gpu().delay(3_s);
        const bool waiting = (calls.yes + calls.no == 0) && !cdrom.isIdle();
        cdrom.cancel();
        co_await app.gpu().delay(20_ms);
        // Without a disc, Init can be complete before the interrupt is gone.
        const bool done = acknowledged && !m_disc && (calls.yes == 1);
        check(acknowledged ? "silent after the acknowledge" : "silent from the start",
              done || (waiting && (calls.no == 1) && (calls.yes == 0) && cdrom.isIdle()), calls.no);
        IMask.set(IRQ::CDRom);
        check("  works after", co_await recover(), 0);
    }
}

// What runs right after the callback of a cancelled blocking action finds the drive idle
// while the interrupt is still masked. The action it starts is not part of the blocking
// one, which ends at once, and gets its callback from the main loop, not from the
// interrupt handler.
psyqo::Coroutine<> TestScene::wakeOfBlockingAction() {
    auto& cdrom = app.m_cdrom;
    auto& gpu = app.gpu();
    unsigned bad = 0;
    unsigned waited = 0;
    unsigned answers = 0;
    unsigned fromHandler = 0;
    for (unsigned i = 0; i < 10; i++) {
        bool started = false;
        gpu.armTimer(gpu.now(), [&](uint32_t) {
            cdrom.cancel();
            psyqo::Kernel::queueCallback([&]() {
                if (!cdrom.isIdle()) return;
                started = true;
                cdrom.reset([&](bool) {
                    uint32_t sr;
                    asm volatile("mfc0 %0, $12\n\tnop" : "=r"(sr));
                    answers++;
                    if ((sr & 1) == 0) fromHandler++;
                });
            });
        });
        if (cdrom.resetBlocking(gpu) || !started) bad++;
        if (cdrom.isIdle()) waited++;
        TimeLimit limit(10_s);
        while (!cdrom.isIdle()) co_await gpu.delay(1_ms);
    }
    check("an action in the wake of a blocking one", (bad == 0) && (answers == 10), bad);
    check("  is not waited for", waited == 0, waited);
    check("  is answered from the main loop", fromHandler == 0, fromHandler);
    check("  the interrupt is on", IMask.isSet(IRQ::CDRom), 0);
    check("  works after", co_await recover(), 0);
}

// A timer that polls the drive whenever the device is idle runs beside blocking actions.
// Its callback has to come from the main loop, and not from the interrupt handler.
psyqo::Coroutine<> TestScene::pollingTimer() {
    auto& cdrom = app.m_cdrom;
    auto& gpu = app.gpu();
    unsigned answers = 0;
    unsigned fromHandler = 0;
    uint8_t status = 0;
    const auto timer = gpu.armPeriodicTimer(1_ms, [&](uint32_t) {
        if (!cdrom.isIdle()) return;
        cdrom.getStatus(&status, [&](bool) {
            uint32_t sr;
            asm volatile("mfc0 %0, $12\n\tnop" : "=r"(sr));
            answers++;
            if ((sr & 1) == 0) fromHandler++;
        });
    });
    for (unsigned i = 0; i < 300; i++) {
        while (!cdrom.isIdle()) co_await gpu.delay(100);
        cdrom.getTOCSizeBlocking(gpu);
        // A blocking action leaves no idle moment to the timer.
        co_await gpu.delay(2_ms);
    }
    gpu.cancelTimer(timer);
    while (!cdrom.isIdle()) co_await gpu.delay(1_ms);
    check("a polling timer beside blocking actions", (answers > 0) && (fromHandler == 0), fromHandler);
    check("  the interrupt is on", IMask.isSet(IRQ::CDRom), answers);
}

// Timers run while a blocking action waits, so one that is armed before can end it.
psyqo::Coroutine<> TestScene::blockingAction() {
    auto& cdrom = app.m_cdrom;
    auto& gpu = app.gpu();
    unsigned bad = 0;
    for (unsigned i = 0; i < 10; i++) {
        gpu.armTimer(gpu.now(), [&cdrom](uint32_t) { cdrom.cancel(); });
        if (cdrom.resetBlocking(gpu) || !cdrom.isIdle()) bad++;
        if (!cdrom.resetBlocking(gpu) && !cdrom.resetBlocking(gpu)) bad++;
    }
    check("a timer ends a blocking action", bad == 0, bad);
    check("  works after", co_await recover(), 0);
}

psyqo::Coroutine<> TestScene::taskQueue() {
    auto& cdrom = app.m_cdrom;
    unsigned caught = 0;
    unsigned finished = 0;
    unsigned second = 0;
    psyqo::TaskQueue queue;
    queue.startWith(cdrom.scheduleReset())
        .then([&second](auto task) {
            second++;
            task->resolve();
        })
        .butCatch([&caught](auto) { caught++; })
        .finally([&finished](auto) { finished++; });
    queue.run();
    cdrom.cancel();
    co_await app.gpu().delay(20_ms);
    check("a task queue fails over", (caught == 1) && (finished == 1) && (second == 0), caught);
    check("  works after", co_await recover(), 0);
}

psyqo::Coroutine<> TestScene::location() {
    auto& cdrom = app.m_cdrom;
    unsigned asked = 0;
    unsigned wrong = 0;
    unsigned lost = 0;
    for (unsigned i = 0; i < 6; i++) {
        Calls play;
        unsigned answers = 0;
        unsigned nulls = 0;
        cdrom.playCDDADisc(psyqo::MSF(150), [&play](bool success) { play(success); });
        {
            TimeLimit limit(10_s);
            while (play.yes + play.no == 0) co_await app.gpu().delay(1_ms);
        }
        if (play.no == 0) {
            asked++;
            cdrom.getPlaybackLocation([&](psyqo::CDRomDevice::PlaybackLocation* location) {
                location ? answers++ : nulls++;
                // Comes before the end of the playback.
                if (play.no) wrong++;
            });
            // The late ones find the answer there, waiting for the main loop.
            spin(i * 1024);
            cdrom.cancel();
            co_await app.gpu().delay(50_ms);
            if ((answers + nulls != 1) || (play.no != 1) || (play.yes != 1)) wrong++;
            if ((i == 0) && (nulls != 1)) wrong++;
        }
        if (!co_await recover()) lost++;
    }
    // A console may refuse to play the disc it has. The emulator plays the one of setup.lua.
    const bool plays = (asked != 0) || !m_disc || !pcsx_present();
    if (asked == 0) ramsyscall_printf("location: SKIPPED, nothing plays\n");
    check("location: answered once", plays && (wrong == 0), asked);
    check("  works after", lost == 0, lost);
}

// A Pause the drive refuses leaves it reading, and its sectors then come in
// between the answers to other commands. Here nothing pauses it in the first place.
psyqo::Coroutine<> TestScene::straySectors() {
    auto& cdrom = app.m_cdrom;
    uint8_t status = 0;
    psyqo::Hardware::CDRom::CDRomCommandBuffer arguments;
    // Not a command. Its error is what a refused one gives.
    const bool refused = !co_await cdrom.command(0x1f, arguments, &status);
    arguments.set(0, 2, 0x16);
    const bool located = co_await cdrom.command(0x02, arguments, &status);
    psyqo::Hardware::CDRom::CDRomCommandBuffer none;
    const bool reading = co_await cdrom.command(0x06, none, &status);
    co_await app.gpu().delay(500_ms);
    unsigned good = 0;
    for (unsigned i = 0; i < 50; i++) {
        if (co_await cdrom.getStatus(&status) && (status & 0x20)) good++;
        co_await app.gpu().delay(3_ms);
    }
    check("stray sectors: status while reading", refused && located && reading && (good == 50), good);
    check("  works after", co_await recover(), 0);
}

psyqo::Coroutine<> TestScene::run() {
    auto& cdrom = app.m_cdrom;
    check("the drive works", co_await recover(), 0);
    if (s_failures) finish(1);
    // Right after power-on, or without a disc, there is nothing to read yet, or ever.
    for (unsigned i = 0; (i < 3) && !m_disc; i++) {
        co_await app.gpu().delay(500_ms);
        uint32_t again = 1;
        m_disc = co_await read(SECTORS, &m_sum) && (s_buffer[1] == 'C') && (s_buffer[2] == 'D') &&
                 co_await read(SECTORS, &again) && (m_sum == again);
        if (!co_await recover()) check("the drive works", false, i);
    }
    ramsyscall_printf("%s\n", m_disc ? "a disc to read" : "SKIPPED: what needs a disc the drive reads");

    co_await nothingInProgress();
    co_await alreadyComplete();
    co_await fromCallbacks();
    co_await silentDrive();
    co_await pollingTimer();
    co_await wakeOfBlockingAction();
    co_await blockingAction();
    co_await taskQueue();
    co_await location();
    if (m_disc) co_await straySectors();

    using Callback = eastl::function<void(bool)>;
    psyqo::CDRomDevice::DiscID id;
    psyqo::MSF toc[100];
    co_await cancelAt("Init", [&](Callback&& callback) { cdrom.reset(eastl::move(callback)); }, 24);
    co_await cancelAt("GetID", [&](Callback&& callback) { cdrom.getDiscID(&id, eastl::move(callback)); }, 24);
    co_await cancelAt(
        "the table of contents", [&](Callback&& callback) { cdrom.readTOC(toc, 100, eastl::move(callback)); }, 12);
    co_await cancelAt(
        "a read", [&](Callback&& callback) { cdrom.readSectors(16, SECTORS, s_buffer, eastl::move(callback)); }, 24);
    co_await cancelAt(
        "a playback", [&](Callback&& callback) { cdrom.playCDDADisc(psyqo::MSF(150), eastl::move(callback)); }, 24);
    if (m_disc) {
        // A minute into the disc, or as far as it goes.
        co_await cancelAt(
            "a seek", [&](Callback&& callback) { cdrom.readSectors(4500, 1, s_buffer, eastl::move(callback)); }, 12);
    }

    co_await cancelFinely("Init", [&](Callback&& callback) { cdrom.reset(eastl::move(callback)); }, 64);
    co_await cancelFinely("GetID", [&](Callback&& callback) { cdrom.getDiscID(&id, eastl::move(callback)); }, 64);
    co_await cancelFinely(
        "the table of contents", [&](Callback&& callback) { cdrom.readTOC(toc, 100, eastl::move(callback)); }, 64);

    if (m_disc) co_await seekEndsInReset();

    ramsyscall_printf("%d resets, %d more failed and were tried again, %d seconds\n", m_resets, m_retries,
                      app.gpu().getLiveFrameCount() / app.gpu().getRefreshRate());
    if (s_failures == 0) {
        ramsyscall_printf("All CD-ROM cancel checks passed %s a disc to read\n", m_disc ? "with" : "without");
    } else {
        ramsyscall_printf("%d checks FAILED\n", s_failures);
    }
    finish(s_failures == 0 ? 0 : 1);
}

int main() { return app.run(); }
