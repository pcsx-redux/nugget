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

// AdvancedPad::defaultToAnalog, against a pad with a software switch on port 1
// (an SCPH-110 or a DualShock 2, or slot 1 of a multitap with one), starting in
// digital mode, with nobody touching it:
//   - nothing changes before the call
//   - the pad goes to analog mode after the call, without a disconnection
//   - a pad which reset itself, as they do when not polled for about three
//     seconds, is switched again
//   - after defaultToAnalog(false), it is not
//
// The pads on the other port and slots are printed, and must not be seen as
// disconnected either.
//
// Grading: every check prints PASS or FAIL, and the run ends on
// "pad-analog: all K checks passed" only when every check passed.

#include <stdint.h>

#include "common/hardware/pcsxhw.h"
#include "common/kernel/pcdrv.h"
#include "common/syscalls/syscalls.h"
#include "psyqo/advancedpad.hh"
#include "psyqo/application.hh"
#include "psyqo/gpu.hh"
#include "psyqo/kernel.hh"
#include "psyqo/scene.hh"
#include "psyqo/sio0-bus.hh"

#ifndef PAD_INDEX
#define PAD_INDEX 0
#endif

namespace {

using Pads = psyqo::AdvancedPad;
constexpr Pads::Pad kPad = static_cast<Pads::Pad>(PAD_INDEX);
constexpr unsigned kSettle = 60;
constexpr unsigned kSilence = 240;

class PadAnalogTest final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    Pads m_pads;
};

class TestScene final : public psyqo::Scene {
    void frame() override;
    void next() {
        m_state++;
        m_frames = 0;
    }
    unsigned m_state = 0;
    unsigned m_frames = 0;
    unsigned m_sawDigital = 0;
    uint8_t m_types[8] = {0, 0, 0, 0, 0, 0, 0, 0};
};

PadAnalogTest app;
TestScene scene;

unsigned s_checks = 0;
unsigned s_failures = 0;
unsigned s_disconnections = 0;

void check(bool pass, const char* name) {
    s_checks++;
    if (!pass) s_failures++;
    ramsyscall_printf("%s %s\n", pass ? "PASS" : "FAIL", name);
}

[[noreturn]] void finish() {
    // PCSX-Redux can show a character twice when an interrupt falls on the BIOS call that prints it.
    psyqo::Kernel::fastEnterCriticalSection();
    if (s_failures == 0) {
        ramsyscall_printf("pad-analog: all %d checks passed\n", s_checks);
    } else {
        ramsyscall_printf("pad-analog: %d of %d checks FAILED\n", s_failures, s_checks);
    }
    int code = s_failures == 0 ? 0 : 1;
    pcsx_exit(code);
    PCexitBreak(code);
    while (1);
}

}  // namespace

void PadAnalogTest::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
    m_pads.initialize();
}

void PadAnalogTest::createScene() {
    m_pads.setOnEvent([](Pads::Event event) {
        if (event.type != Pads::Event::PadDisconnected) return;
        ramsyscall_printf("pad %d disconnected\n", static_cast<int>(event.pad));
        s_disconnections++;
    });
    pushScene(&scene);
}

void TestScene::frame() {
    auto& pads = app.m_pads;
    for (unsigned i = 0; i < 8; i++) {
        const uint8_t type = pads.getPadType(static_cast<Pads::Pad>(i));
        if (type == m_types[i]) continue;
        ramsyscall_printf("state %d frame %d: pad %d type %02x\n", m_state, m_frames, i, type);
        m_types[i] = type;
    }
    const uint8_t type = pads.getPadType(kPad);
    m_frames++;
    switch (m_state) {
        case 0:
            if (m_frames < kSettle) break;
            check(pads.isPadConnected(kPad), "a pad is there");
            check(type == Pads::PadType::DigitalPad, "digital mode before the call");
            pads.defaultToAnalog();
            next();
            break;
        case 1:
            if (m_frames < kSettle) break;
            check(type == Pads::PadType::AnalogPad && pads.hasAnalog(kPad), "analog mode after the call");
            for (unsigned i = 0; i < 4; i++) {
                const uint8_t adc = pads.getAdc(kPad, i);
                ramsyscall_printf("stick byte %d: %02x\n", i, adc);
            }
            check(s_disconnections == 0, "no pad was seen as disconnected");
            // The pads are not polled while something else has the bus.
            psyqo::SIO0Bus::acquire();
            next();
            break;
        case 2:
            if (m_frames < kSilence) break;
            psyqo::SIO0Bus::release();
            m_sawDigital = 0;
            next();
            break;
        case 3:
            if (type == Pads::PadType::DigitalPad) m_sawDigital++;
            if (m_frames < kSettle) break;
#ifndef PCSX_TESTS
            check(m_sawDigital != 0, "the pad reset itself while it was not polled");
#endif
            check(type == Pads::PadType::AnalogPad, "analog mode again after the reset");
            pads.defaultToAnalog(false);
            psyqo::SIO0Bus::acquire();
            next();
            break;
        case 4:
            if (m_frames < kSilence) break;
            psyqo::SIO0Bus::release();
            next();
            break;
        case 5:
            if (m_frames < kSettle) break;
#ifndef PCSX_TESTS
            check(type == Pads::PadType::DigitalPad, "digital mode after a reset, once turned off");
#endif
            check(s_disconnections == 0, "still no disconnection");
            finish();
    }
}

int main() { return app.run(); }
