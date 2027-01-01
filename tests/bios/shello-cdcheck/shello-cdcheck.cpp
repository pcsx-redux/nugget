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

// The shell's disc checker on a drive that stops answering. The disc comes from
// setup.lua. Past a given number of its interrupts, the CD-ROM registers raise none
// for a completion: every command is then acknowledged, and none completes, which
// is what a worn drive does to Init.

#include <stdint.h>

#include "common/hardware/pcsxhw.h"
#include "common/kernel/events.h"
#include "common/syscalls/syscalls.h"
#include "psyqo/application.hh"
#include "psyqo/hardware/cdrom.hh"
#include "psyqo/kernel.hh"
#include "psyqo/scene.hh"
#include "shello/cdcheck.hh"

namespace {

using psyqo::Hardware::CDRom::CauseMask;
using shello::CDChecker;

class CheckerTest final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    CDChecker m_checker;
};

class TestScene final : public psyqo::Scene {
    void frame() override;
    void next(const char* name, bool pass);

    unsigned m_step = 0;
    unsigned m_confirms = 0;
    uint32_t m_since = 0;
};

CheckerTest app;
TestScene scene;
unsigned s_failures = 0;

volatile bool s_silent = false;
volatile unsigned s_answers = 0;

void goSilent(unsigned answers) {
    s_answers = answers;
    s_silent = true;
}

// The drive does not answer the command it was just sent. Each command turns the interrupts
// back on, so it does answer the next one.
void dropAnswer() {
    psyqo::Kernel::fastEnterCriticalSection();
    CauseMask = 0x18;
    psyqo::Kernel::fastLeaveCriticalSection();
}

void answerAgain() {
    s_silent = false;
    psyqo::Kernel::fastEnterCriticalSection();
    CauseMask = 0x1f;
    psyqo::Kernel::fastLeaveCriticalSection();
}

}  // namespace

void CheckerTest::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::NTSC)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
    m_checker.prepare(gpu());
    const uint32_t event = psyqo::Kernel::openEvent(EVENT_CDROM, 0x1000, EVENT_MODE_CALLBACK, []() {
        if (!s_silent) return;
        if (s_answers) {
            s_answers = s_answers - 1;
        } else {
            // Bit 0 is in the acknowledge, a sector and an error, but not in a completion.
            CauseMask = 0x19;
        }
    });
    syscall_enableEvent(event);
}

void CheckerTest::createScene() {
    pushScene(&scene);
    goSilent(0);
    m_checker.start();
}

void TestScene::next(const char* name, bool pass) {
    const uint32_t frames = app.gpu().getLiveFrameCount();
    ramsyscall_printf("%-44s %3d s  %s\n", name, (frames - m_since) / 60, pass ? "PASS" : "FAIL");
    if (!pass) s_failures++;
    m_since = frames;
    m_step++;
}

void TestScene::frame() {
    auto& checker = app.m_checker;
    const uint32_t seconds = (app.gpu().getLiveFrameCount() - m_since) / 60;
    const bool drive = checker.isError() && (checker.failure() == CDChecker::Failure::Drive);
    switch (m_step) {
        case 0:
            // Init can take 3.3 seconds, and gets three times as much.
            if (checker.isError() || (seconds > 15))
                next("Init never completes: a drive error", drive && (seconds >= 5));
            break;
        case 1:
            if (!drive || (seconds > 40)) {
                next("  and it stays one", drive);
                answerAgain();
            }
            break;
        case 2:
            if (checker.isSuccess() || (seconds > 30)) {
                next("  until the drive answers", checker.isSuccess());
                // Status, Init twice, and GetID twice go well.
                goSilent(8);
                checker.start();
            }
            break;
        case 3:
            // The drive can take 51 seconds to report a sector it cannot read.
            if (checker.isError() || (seconds > 70)) {
                next("a read is not answered: a drive error", drive && (seconds > 51));
                answerAgain();
            }
            break;
        case 4:
            if (checker.isSuccess() || (seconds > 30)) {
                next("  until the drive answers", checker.isSuccess());
                checker.confirm();
                dropAnswer();
            }
            break;
        case 5:
            // From the third time on, the checker asks again. Not without a reset, though.
            if (checker.isConfirmed() || !checker.isSuccess() || (seconds > 40)) {
                next("the lid is not answered for: not confirmed",
                     !checker.isConfirmed() && (seconds >= 5) && (seconds <= 15));
                answerAgain();
            }
            break;
        case 6:
            if (!checker.isSuccess() && (seconds <= 30)) break;
            next("  until the drive answers", checker.isSuccess());
            checker.confirm();
            if (++m_confirms < 3) {
                dropAnswer();
                m_step = 5;
            }
            break;
        case 7:
            if (!checker.isConfirmed() && (seconds <= 15)) break;
            next("the drive answers: confirmed", checker.isConfirmed());
            break;
        default:
            if (s_failures == 0) syscall_puts("All disc checker checks passed\n");
            pcsx_exit(s_failures == 0 ? 0 : 1);
    }
}

int main() { return app.run(); }
