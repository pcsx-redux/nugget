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

// How StrPlayer stops: at the end, when told to, and on a drive that goes quiet.
// The disc comes from setup.lua. A masked CD-ROM interrupt stands for the drive
// that does not answer: the answer stays pending, and comes late once unmasked.

#include "psyqo-paths/str-player.hh"

#include <stdint.h>

#include "common/hardware/pcsxhw.h"
#include "common/kernel/events.h"
#include "common/kernel/pcdrv.h"
#include "common/syscalls/syscalls.h"
#include "psyqo/application.hh"
#include "psyqo/cdrom-device.hh"
#include "psyqo/hardware/cpu.hh"
#include "psyqo/iso9660-parser.hh"
#include "psyqo/kernel.hh"
#include "psyqo/scene.hh"

namespace {

using psyqo::Hardware::CPU::IMask;
using psyqo::Hardware::CPU::IReg;
using psyqo::Hardware::CPU::IRQ;
using psyqo::paths::StrPlayer;
using Status = StrPlayer::Status;

class PlayerTest final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::CDRomDevice m_cdrom;
    psyqo::ISO9660Parser m_parser = psyqo::ISO9660Parser(&m_cdrom);
};

class TestScene final : public psyqo::Scene {
    void frame() override;
};

PlayerTest app;
TestScene scene;
unsigned s_failures = 0;
uint32_t s_lba = 0;
uint32_t s_sectors = 0;
bool s_resolved = false;

// At this frame, the vblank interrupt unmasks the CD-ROM one.
volatile uint32_t s_unmaskAt = 0;

uint32_t now() { return app.gpu().getLiveFrameCount(); }
uint32_t seconds(uint32_t n) { return n * app.gpu().getRefreshRate(); }

void check(const char* name, bool pass, uint32_t value) {
    if (!pass) s_failures++;
    ramsyscall_printf("%-60s %5d  %s\n", name, value, pass ? "PASS" : "FAIL");
}

// Late answers can fail a reset, so it gets a few tries.
bool resets() {
    for (unsigned i = 0; i < 3 && app.m_cdrom.isIdle(); i++) {
        bool ok = false;
        app.m_cdrom.reset([&ok](bool success) { ok = success; });
        const uint32_t start = now();
        while (!app.m_cdrom.isIdle() && now() - start < seconds(5)) psyqo::Kernel::Internal::pumpCallbacks();
        if (ok) return true;
    }
    return false;
}

// Lets one pending answer of the drive through.
void step() {
    const uint32_t start = now();
    while (!IReg.isSet(IRQ::CDRom) && now() - start < seconds(2));
    IMask.set(IRQ::CDRom);
    psyqo::Hardware::CPU::flushWriteQueue();
    IMask.clear(IRQ::CDRom);
    psyqo::Hardware::CPU::flushWriteQueue();
}

void playsToTheEnd(const char* name) {
    StrPlayer player(app.m_cdrom, app.gpu());
    const bool playing = player.play(s_lba, 100);
    const Status status = player.frame();
    check(name, playing && status == Status::ENDED && player.stats().otherSectors == 100, unsigned(status));
}

// The drive goes quiet after 20 sectors, for four and a half seconds: the player gives
// up on the sectors after three, and the drive answers its pause command.
void goesQuiet(const char* name, uint32_t sectors, Status expected) {
    StrPlayer player(app.m_cdrom, app.gpu());
    player.play(s_lba, sectors);
    while (player.stats().otherSectors < 20) psyqo::Kernel::Internal::pumpCallbacks();
    IMask.clear(IRQ::CDRom);
    psyqo::Hardware::CPU::flushWriteQueue();
    s_unmaskAt = now() + seconds(9) / 2;
    const Status status = player.frame();
    check(name, status == expected, unsigned(status));
    check("  sectors that came in", player.stats().otherSectors < 25, player.stats().otherSectors);
    check("  the drive is idle", app.m_cdrom.isIdle(), 0);
    playsToTheEnd("  and the next movie plays");
}

// The drive leaves the answer to one of the commands of play() out, and gives it
// after the player is gone, while the next reset waits for its own.
void unanswered(const char* name, unsigned answers, bool stop) {
    ramsyscall_printf("%s\n", name);
    IMask.clear(IRQ::CDRom);
    psyqo::Hardware::CPU::flushWriteQueue();
    {
        StrPlayer player(app.m_cdrom, app.gpu());
        check("  play()", player.play(s_lba, s_sectors), 0);
        while (answers--) step();
        const uint32_t start = now();
        if (stop) {
            player.stop();
        } else {
            const Status status = player.frame();
            check("  frame() returns FAILED", status == Status::FAILED, unsigned(status));
        }
        check("  within 7 seconds", now() - start < seconds(7), now() - start);
        check("  the device is idle", app.m_cdrom.isIdle(), 0);
    }
    IMask.set(IRQ::CDRom);
    check("  a reset works", resets(), 0);
    playsToTheEnd("  and the next movie plays");
}

[[noreturn]] void finish(int code) {
    pcsx_exit(code);
    PCexitBreak(code);
    while (1);
}

}  // namespace

void PlayerTest::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
    m_cdrom.prepare();
    const uint32_t event = psyqo::Kernel::openEvent(0xf2000003, 2, EVENT_MODE_CALLBACK, []() {
        if (now() == s_unmaskAt) IMask.set(IRQ::CDRom);
    });
    syscall_enableEvent(event);
}

void PlayerTest::createScene() {
    pushScene(&scene);
    m_cdrom.reset([this](bool) {
        m_parser.initialize([this](bool) {
            psyqo::paths::resolveMovie(m_parser, "MOVIE.STR;1", [](bool success, uint32_t lba, uint32_t sectors) {
                s_lba = lba;
                s_sectors = sectors;
                s_resolved = true;
                check("find the movie", success && sectors == 3000, sectors);
            });
        });
    });
}

void TestScene::frame() {
    if (!s_resolved) return;
    if (s_failures) finish(1);

    playsToTheEnd("a movie ends");

    // 3000 sectors take 20 seconds.
    {
        StrPlayer player(app.m_cdrom, app.gpu());
        player.play(s_lba, s_sectors);
        const uint32_t start = now();
        player.stop();
        check("stop() right after play(): frames", now() - start < seconds(2), now() - start);
        check("  the drive is idle", app.m_cdrom.isIdle(), 0);
        playsToTheEnd("  and the next movie plays");
    }
    {
        StrPlayer player(app.m_cdrom, app.gpu());
        player.play(s_lba, s_sectors);
        while (player.stats().otherSectors < 10) psyqo::Kernel::Internal::pumpCallbacks();
        const uint32_t start = now();
        player.stop();
        check("stop() in the movie: frames", now() - start < seconds(2), now() - start);
        playsToTheEnd("  and the next movie plays");
    }
    // A second of movie is 150 sectors.
    goesQuiet("quiet 2980 sectors before the end", 3000, Status::FAILED);
    goesQuiet("quiet 180 sectors before the end", 200, Status::FAILED);
    goesQuiet("quiet 120 sectors before the end", 140, Status::ENDED);
    // Past the end of the disc.
    {
        StrPlayer player(app.m_cdrom, app.gpu());
        player.play(300000, 100);
        const Status status = player.frame();
        check("a short movie which cannot be read: FAILED", status == Status::FAILED, unsigned(status));
        check("  sectors that came in", player.stats().otherSectors == 0, player.stats().otherSectors);
        playsToTheEnd("  and the next movie plays");
    }
    unanswered("no answer to the first command", 0, false);
    unanswered("no answer to the read command", 3, false);
    unanswered("no answer to the first command, stop()", 0, true);
    unanswered("no answer to the read command, stop()", 3, true);

    // PCSX-Redux can show a character twice when an interrupt falls on the BIOS call that prints it.
    psyqo::Kernel::fastEnterCriticalSection();
    if (s_failures == 0) ramsyscall_printf("str-player: all checks passed\n");
    finish(s_failures != 0);
}

int main() { return app.run(); }
