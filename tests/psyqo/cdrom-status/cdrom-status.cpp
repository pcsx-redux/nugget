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

// CDRomDevice::getStatus() and getDiscID(), and what the lid does to them.
//
//   disc     a data disc identifies as one, with the lid closed
//   command  commands without a method of their own, one the drive takes and one it
//            answers with an error, which leaves the device ready for the next
//   idle     the lid opens on a spinning drive with no command in flight: the
//            drive raises an error nobody asked for, and the program goes on
//   open     the status says the lid is open, and there is no disc to identify
//   closed   the first status after the lid closed still says open, the next
//            one does not, and the disc identifies again
//   reading  the lid opens in the middle of a read: the read fails, and the
//            device takes commands again
//
// The lid is moved by setup.lua, so this runs in the emulator only.

#include <stdint.h>

#include "common/hardware/pcsxhw.h"
#include "common/syscalls/syscalls.h"
#include "psyqo/application.hh"
#include "psyqo/cdrom-device.hh"
#include "psyqo/coroutine.hh"
#include "psyqo/gpu.hh"
#include "psyqo/scene.hh"

namespace {

using namespace psyqo::timer_literals;
using Kind = psyqo::CDRomDevice::DiscID::Kind;

constexpr uint8_t SLOT_OPEN = 0xd0;
constexpr uint8_t SLOT_CLOSE = 0xd1;
constexpr uint8_t SLOT_DISC = 0xd2;

class CDRomStatusTest final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::CDRomDevice m_cdrom;
};

class TestScene final : public psyqo::Scene {
    void start(StartReason) override;
    psyqo::Coroutine<> run();

    psyqo::Coroutine<> m_coroutine;
    alignas(4) uint8_t m_buffer[2048 * 16];
};

CDRomStatusTest app;
TestScene scene;

unsigned s_failures = 0;

void check(const char *name, bool ok, unsigned value) {
    ramsyscall_printf("%-32s %02x  %s\n", name, value, ok ? "PASS" : "FAIL");
    if (!ok) s_failures++;
}

}  // namespace

void CDRomStatusTest::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::NTSC)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
    m_cdrom.prepare();
}

void CDRomStatusTest::createScene() { pushScene(&scene); }

void TestScene::start(StartReason) {
    m_coroutine = run();
    m_coroutine.resume();
}

psyqo::Coroutine<> TestScene::run() {
    auto &cdrom = app.m_cdrom;
    auto &gpu = app.gpu();
    uint8_t status = 0;
    psyqo::CDRomDevice::DiscID id;

    pcsx_execSlot(SLOT_DISC);
    bool ok = co_await cdrom.reset();
    check("disc: reset", ok, ok);
    ok = co_await cdrom.getDiscID(&id);
    check("disc: identified", ok && (id.kind == Kind::LICENSED) && (id.type == 0x20), unsigned(id.kind));
    ok = co_await cdrom.readSectorsForCoroutine(16, 1, m_buffer);
    check("disc: read", ok && (m_buffer[1] == 'C') && (m_buffer[2] == 'D'), ok);
    ok = co_await cdrom.getStatus(&status);
    check("disc: motor on, lid closed", ok && ((status & 0x12) == 0x02), status);

    psyqo::Hardware::CDRom::CDRomCommandBuffer none;
    status = 0;
    ok = co_await cdrom.command(0x13, none, &status);
    check("command: acknowledged", ok && ((status & 0x13) == 0x02), status);
    // The start of a track, which is an error for one that is not there.
    psyqo::Hardware::CDRom::CDRomCommandBuffer track;
    track.set(1);
    ok = co_await cdrom.command(0x14, track, &status);
    check("command: with an argument", ok && ((status & 0x13) == 0x02), status);
    track.set(0x50);
    ok = co_await cdrom.command(0x14, track, &status);
    check("command: with a wrong one", !ok, status);
    status = 0;
    ok = co_await cdrom.command(0x50, none, &status);
    check("command: refused", !ok && (status & 0x01), status);
    ok = co_await cdrom.getStatus(&status);
    check("command: status after", ok && ((status & 0x12) == 0x02), status);

    pcsx_execSlot(SLOT_OPEN);
    co_await gpu.delay(100_ms);
    check("idle: still running", true, 0);

    ok = co_await cdrom.getStatus(&status);
    check("open: status", ok && ((status & 0x12) == 0x10), status);
    ok = co_await cdrom.getStatus(&status);
    check("open: status again", ok && (status & 0x10), status);
    ok = co_await cdrom.getDiscID(&id);
    check("open: no disc to identify", !ok && (id.kind == Kind::NOT_READY), unsigned(id.kind));

    pcsx_execSlot(SLOT_CLOSE);
    ok = co_await cdrom.getStatus(&status);
    check("closed: first status", ok && (status & 0x10), status);
    ok = co_await cdrom.getStatus(&status);
    check("closed: next status", ok && ((status & 0x10) == 0), status);
    ok = co_await cdrom.reset();
    check("closed: reset", ok, ok);
    ok = co_await cdrom.getDiscID(&id);
    check("closed: identified", ok && (id.kind == Kind::LICENSED), unsigned(id.kind));

    gpu.armTimer(gpu.now() + 60_ms, [](uint32_t) { pcsx_execSlot(SLOT_OPEN); });
    ok = co_await cdrom.readSectorsForCoroutine(16, 16, m_buffer);
    check("reading: fails", !ok, ok);
    co_await gpu.delay(100_ms);
    ok = co_await cdrom.getStatus(&status);
    check("reading: status after", ok && (status & 0x10), status);

    if (s_failures == 0) {
        syscall_puts("All CD-ROM status checks passed\n");
    } else {
        ramsyscall_printf("%d checks FAILED\n", s_failures);
    }
    pcsx_exit(s_failures == 0 ? 0 : 1);
}

int main() { return app.run(); }
