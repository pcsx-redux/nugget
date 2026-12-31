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

// Pulls the card out of slot 1 between two bytes of a sector transfer, for each
// form of the psyqo MemoryCard calls. THIS TEST OVERWRITES THAT CARD. It needs
// the emulator, started with -exec dofile('tests/sio/memcard-eject/setup.lua').
//
// A second handler on the controller interrupt counts the acknowledges of the
// transfer and pulls the card at a chosen one. With the card gone for good, the
// transfer times out, its retries find no card, and the call has to complete
// once, with Error::NoCard, in less than a second. It has to leave the bus
// released: the pad polls again, and once the card is back the same form works.
// With the card put back a few frames after the pull, before the timeout, the
// first attempt still fails and a retry has to succeed.
//
// Grading: every check prints PASS or FAIL, and the run ends on
// "memcard-eject: all K checks passed" only when every check passed.

#include <stdint.h>

#include "common/hardware/counters.h"
#include "common/hardware/pcsxhw.h"
#include "common/kernel/events.h"
#include "common/syscalls/syscalls.h"
#include "psyqo/advancedpad.hh"
#include "psyqo/application.hh"
#include "psyqo/coroutine.hh"
#include "psyqo/gpu.hh"
#include "psyqo/hardware/cpu.hh"
#include "psyqo/hardware/sio.hh"
#include "psyqo/kernel.hh"
#include "psyqo/memory-card-filesystem.hh"
#include "psyqo/memory-card.hh"
#include "psyqo/scene.hh"
#include "psyqo/sio0-bus.hh"
#include "psyqo/task.hh"

namespace {

using MC = psyqo::MemoryCard;
using FS = psyqo::MemoryCardFileSystem;
using Error = MC::Error;
using namespace psyqo::Hardware;

constexpr MC::Port kPort = MC::Port::Port0;
constexpr uint16_t kSector = 0x155;
constexpr unsigned kGiveUpFrames = 180;
constexpr unsigned kMaxFrames = 50;
constexpr unsigned kPollFrames = 10;

enum Lua : uint8_t { PULL = 1, INSERT };

enum class Form { Blocking, Callback, Pump, Coroutine, Tasks, FileSystem };

struct Case {
    const char *name;
    Form form;
    bool write;
    unsigned pullAt;            // The acknowledge to pull the card at.
    unsigned putBackAfter = 0;  // In vblanks after the pull, 0 for never.
};

constexpr Case kCases[] = {
    {"blocking read, address", Form::Blocking, false, 5},
    {"blocking read, data", Form::Blocking, false, 60},
    {"blocking write, data", Form::Blocking, true, 60},
    {"blocking write, after the checksum", Form::Blocking, true, 135},
    {"callback read, address", Form::Callback, false, 5},
    {"callback read, data", Form::Callback, false, 60},
    {"callback write, data", Form::Callback, true, 60},
    {"callback write, after the checksum", Form::Callback, true, 135},
    {"pumpCallbacks loop, read", Form::Pump, false, 60},
    {"pumpCallbacks loop, write", Form::Pump, true, 60},
    {"coroutine read", Form::Coroutine, false, 60},
    {"coroutine write", Form::Coroutine, true, 60},
    {"task queue read", Form::Tasks, false, 60},
    {"task queue write", Form::Tasks, true, 60},
    {"asynchronous filesystem", Form::FileSystem, false, 60},
    {"blocking read, card put back", Form::Blocking, false, 60, 4},
    {"blocking write, card put back", Form::Blocking, true, 60, 4},
    {"callback read, card put back", Form::Callback, false, 60, 4},
    {"callback write, card put back", Form::Callback, true, 60, 4},
};
constexpr unsigned kCaseCount = sizeof(kCases) / sizeof(kCases[0]);

class EjectTest final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    MC m_card;
    FS m_fs{m_card};
    psyqo::AdvancedPad m_pad;
};

class TestScene final : public psyqo::Scene {
    void frame() override;
    void launch(const Case &c);
    enum class State { Start, Pulled, Polling, Again };
    State m_state = State::Start;
    unsigned m_case = 0;
    unsigned m_frames = 0;
    uint32_t m_start = 0;
    uint32_t m_polls = 0;
};

EjectTest app;
TestScene scene;

unsigned s_checks = 0;
unsigned s_failures = 0;
const char *s_name = "";

// Written by the counting handler.
volatile unsigned s_acks = 0;
volatile unsigned s_pullAt = 0;
volatile unsigned s_putBackAfter = 0;
volatile unsigned s_putBackIn = 0;
volatile uint16_t s_firstAck = 0;
volatile uint16_t s_lastAck = 0;

unsigned s_completions = 0;
Error s_result = Error::OK;
uint32_t s_doneAt = 0;
alignas(4) uint8_t s_pattern[MC::c_sectorSize];
alignas(4) uint8_t s_buffer[MC::c_sectorSize];

// One per launch: a call that never completes keeps its own busy forever.
psyqo::TaskQueue s_queues[kCaseCount * 2];
psyqo::Coroutine<> s_coroutines[kCaseCount * 2];
Error s_taskResult = Error::OK;

void check(bool pass, const char *what) {
    s_checks++;
    if (!pass) s_failures++;
    ramsyscall_printf("%s %s: %s\n", pass ? "PASS" : "FAIL", s_name, what);
}

void completed(Error error) {
    s_completions++;
    s_result = error;
    s_doneAt = app.gpu().getLiveFrameCount();
}

psyqo::Coroutine<> transfer(bool write, uint16_t sector = kSector) {
    if (write) {
        completed(co_await app.m_card.writeSector(kPort, sector, s_pattern));
    } else {
        completed(co_await app.m_card.readSector(kPort, sector, s_buffer));
    }
}

void armPull(unsigned at, unsigned putBackAfter) {
    s_pullAt = 0;
    s_acks = 0;
    s_putBackIn = 0;
    s_putBackAfter = putBackAfter;
    s_pullAt = at;
}

bool patternMatches() { return __builtin_memcmp(s_buffer, s_pattern, sizeof(s_pattern)) == 0; }

[[noreturn]] void finish() {
    if (s_failures == 0) {
        ramsyscall_printf("memcard-eject: all %d checks passed\n", s_checks);
    } else {
        ramsyscall_printf("memcard-eject: %d of %d checks FAILED\n", s_failures, s_checks);
    }
    pcsx_exit(s_failures == 0 ? 0 : 1);
    while (1);
}

}  // namespace

void EjectTest::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
    m_pad.initialize();
    m_card.prepare();
    COUNTERS[2].mode = 0x0200;  // system clock / 8, free running
    uint32_t event = psyqo::Kernel::openEvent(EVENT_CONTROLLER, 0x1000, EVENT_MODE_CALLBACK, []() {
        s_lastAck = COUNTERS[2].value;
        s_acks = s_acks + 1;
        if (s_acks == 1) s_firstAck = s_lastAck;
        if (s_acks == s_pullAt) {
            pcsx_execSlot(PULL);
            s_putBackIn = s_putBackAfter;
        }
    });
    syscall_enableEvent(event);
    // The vblank event psyqo::GPU counts frames with.
    event = psyqo::Kernel::openEvent(0xf2000003, 2, EVENT_MODE_CALLBACK, []() {
        if (!s_putBackIn) return;
        s_putBackIn = s_putBackIn - 1;
        if (!s_putBackIn) pcsx_execSlot(INSERT);
    });
    syscall_enableEvent(event);
}

void EjectTest::createScene() { pushScene(&scene); }

void TestScene::launch(const Case &c) {
    auto &card = app.m_card;
    unsigned instance = m_case * 2 + (m_state == State::Start ? 0 : 1);
    s_completions = 0;
    m_frames = 0;
    m_start = app.gpu().getLiveFrameCount();
    switch (c.form) {
        case Form::Blocking:
            completed(c.write ? card.writeSectorBlocking(kPort, kSector, s_pattern)
                              : card.readSectorBlocking(kPort, kSector, s_buffer));
            break;
        case Form::Callback:
        case Form::Pump:
            if (c.write) {
                card.writeSector(kPort, kSector, s_pattern, completed);
            } else {
                card.readSector(kPort, kSector, s_buffer, completed);
            }
            if (c.form == Form::Callback) break;
            // No frame runs while an application waits like this.
            while (!s_completions && app.gpu().getLiveFrameCount() - m_start < kGiveUpFrames) {
                app.gpu().pumpCallbacks();
            }
            m_frames = kGiveUpFrames;
            break;
        case Form::Coroutine:
            s_coroutines[instance] = transfer(c.write);
            s_coroutines[instance].resume();
            break;
        case Form::Tasks:
            s_queues[instance]
                .startWith(c.write ? card.scheduleWriteSector(kPort, kSector, s_pattern, &s_taskResult)
                                   : card.scheduleReadSector(kPort, kSector, s_buffer, &s_taskResult))
                .butCatch([](auto) {})
                .finally([](auto) { completed(s_taskResult); })
                .run();
            break;
        case Form::FileSystem:
            app.m_fs.getCardState(kPort, completed);
            break;
    }
}

void TestScene::frame() {
    if (m_case == kCaseCount) {
        // Destroying a coroutine that waits for a transfer frees what the
        // awaiter is in, so its end must not resume it. The driver stays usable.
        for (uint16_t sector : {kSector, uint16_t(MC::c_sectorCount)}) {
            s_name = sector == kSector ? "destroyed coroutine" : "destroyed coroutine, bad sector";
            s_completions = 0;
            auto coroutine = transfer(false, sector);
            coroutine.resume();
            unsigned before = s_completions;
            coroutine = {};
            m_start = app.gpu().getLiveFrameCount();
            while (app.gpu().getLiveFrameCount() - m_start < 30) app.gpu().pumpCallbacks();
            check(s_completions == before, "does not resume");
        }
        // With interrupts off no acknowledge is ever serviced. The call fails,
        // and it has to return.
        s_name = "blocking read, interrupts off";
        psyqo::Kernel::fastEnterCriticalSection();
        Error error = app.m_card.readSectorBlocking(kPort, kSector, s_buffer);
        psyqo::Kernel::fastLeaveCriticalSection();
        ramsyscall_printf("%s: %s\n", s_name, MC::errorMessage(error));
        check(error != Error::OK, "returns an error");
        check(app.m_card.readSectorBlocking(kPort, kSector, s_buffer) == Error::OK, "works with interrupts back on");
        finish();
    }

    const Case &c = kCases[m_case];
    s_name = c.name;
    m_frames++;
    switch (m_state) {
        case State::Start:
            if (m_case == 0) {
                for (unsigned i = 0; i < sizeof(s_pattern); i++) s_pattern[i] = static_cast<uint8_t>(i * 7 + 0x5a);
                check(app.m_fs.formatBlocking(app.gpu(), kPort) == Error::OK, "setup: format");
                check(app.m_card.writeSectorBlocking(kPort, kSector, s_pattern) == Error::OK, "setup: write");
            }
            if (c.write) s_pattern[0]++;
            __builtin_memset(s_buffer, 0, sizeof(s_buffer));
            armPull(c.pullAt, c.putBackAfter);
            launch(c);
            m_state = State::Pulled;
            break;
        case State::Pulled: {
            if (!s_completions && m_frames < kGiveUpFrames) break;
            ramsyscall_printf("%s: pulled at ack %d, stopped at %d\n", s_name, c.pullAt, s_acks);
            // The next byte is on the line when the card goes, and nothing answers
            // it. A retry counts more only when it finds the card.
            if (c.putBackAfter) {
                check(s_acks > c.pullAt, "a retry found the card");
            } else {
                check(s_acks == c.pullAt, "the transfer stopped where the card was pulled");
            }
            check(s_completions == 1, "completes");
            if (s_completions) {
                uint32_t frames = s_doneAt - m_start;
                ramsyscall_printf("%s: %s after %d frames\n", s_name, MC::errorMessage(s_result), frames);
                if (c.putBackAfter) {
                    check(s_result == Error::OK, "the retry succeeds");
                    if (c.write) app.m_card.readSectorBlocking(kPort, kSector, s_buffer);
                    check(patternMatches(), "the retry moved the right data");
                } else {
                    check(s_result == Error::NoCard, "reports that there is no card");
                }
                check(frames <= kMaxFrames, "completes in less than a second");
            }
            check(static_cast<uint16_t>(SIO::Ctrl) == 0, "the port is deselected");
            check(!CPU::IMask.isSet(CPU::IRQ::Controller), "the controller interrupt is masked again");
            check(psyqo::SIO0Bus::canPoll() && !psyqo::SIO0Bus::owned(), "the bus is free");
            m_polls = app.m_pad.pollCount();
            m_frames = 0;
            m_state = State::Polling;
            break;
        }
        case State::Polling:
            if (m_frames < kPollFrames) break;
            check(app.m_pad.pollCount() - m_polls >= kPollFrames - 1, "the pad polls");
            check(s_completions <= 1, "completes only once");
            pcsx_execSlot(INSERT);
            __builtin_memset(s_buffer, 0, sizeof(s_buffer));
            armPull(0, 0);
            launch(c);
            m_state = State::Again;
            break;
        case State::Again: {
            if (!s_completions && m_frames < kGiveUpFrames) break;
            check(s_completions == 1 && s_result == Error::OK, "works again with the card back");
            uint16_t ticks = s_lastAck - s_firstAck;
            ramsyscall_printf("%s: %d acknowledges in %d cycles\n", s_name, s_acks, ticks * 8);
            // A blocking read, whatever state this case left the driver in.
            if (c.write || c.form == Form::FileSystem) {
                app.m_card.readSectorBlocking(kPort, kSector, s_buffer);
            }
            check(patternMatches(), "the sector reads back");
            // Frees a driver this case left stuck, for the next one.
            if (!s_completions) app.m_card.readSectorBlocking(kPort, kSector, s_buffer);
            m_case++;
            m_state = State::Start;
            break;
        }
    }
}

int main() { return app.run(); }
