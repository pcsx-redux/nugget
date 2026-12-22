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

// Channels started right after one another with SPU::playADPCM. The SPU looks at the key-on
// registers once every two samples, and a second write before that replaces the first, so a plain
// write per channel loses all but the last one.
//
//   free      getNextFreeChannel() and playADPCM(), 24 times in a row: 24 different channels,
//             and every one of them has to be heard (ENVX not 0 after 2 ms)
//   halves    channels 3, 15, 16 and 23, which are in both registers
//   silenced  silenceChannels() and then playADPCM() on one of them: the SPU ignores key-ons for a
//             voice for a moment after its last one
//
// Each is done 256 times, at different places in a frame.
//
// Exit codes: 0 pass, 1 a channel was lost.

#include <stdint.h>

#include "common/hardware/counters.h"
#include "common/hardware/pcsxhw.h"
#include "common/hardware/spu.h"
#include "common/kernel/pcdrv.h"
#include "common/syscalls/syscalls.h"
#include "psyqo/application.hh"
#include "psyqo/gpu.hh"
#include "psyqo/kernel.hh"
#include "psyqo/scene.hh"
#include "psyqo/spu.hh"

namespace {

constexpr uint32_t kLoopAddr = 0x7000;
constexpr unsigned kRuns = 256;
alignas(4) constexpr uint8_t kLoopSample[16] = {0x00, 0b111, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
// Attack rate 0, sustain level 15, sustain rate 7Fh increasing (held), release rate 0.
constexpr uint32_t kHoldAdsr = 0x1fc0000f;

class SpuKeysTest final : public psyqo::Application {
    void prepare() override;
    void createScene() override;
};

class TestScene final : public psyqo::Scene {
    void frame() override;
};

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

SpuKeysTest app;
TestScene scene;

// Root counter 2 at sysclk/8: 4.2 ticks per microsecond.
void waitTicks(uint16_t ticks) {
    const uint16_t start = COUNTERS[2].value;
    while (static_cast<uint16_t>(COUNTERS[2].value - start) < ticks);
}

void play(uint32_t channel) {
    psyqo::SPU::ChannelPlaybackConfig config;
    config.sampleRate.value = 0x1000;
    config.volumeLeft = 0;
    config.volumeRight = 0;
    config.adsr = kHoldAdsr;
    psyqo::SPU::playADPCM(channel, kLoopAddr, config, true);
}

// How many of the channels in the mask are not heard.
unsigned lost(uint32_t mask) {
    waitTicks(8400);
    unsigned count = 0;
    for (unsigned v = 0; v < 24; v++) count += ((mask >> v) & 1) && (SPU_VOICES[v].currentVolume == 0);
    return count;
}

void quiet(unsigned run) {
    SPU_KEY_OFF_LOW = 0xffff;
    SPU_KEY_OFF_HIGH = 0xff;
    waitTicks(8400 + (run & 63) * 101);
}

}  // namespace

void SpuKeysTest::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::NTSC)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
}

void SpuKeysTest::createScene() { pushScene(&scene); }

void TestScene::frame() {
    COUNTERS[2].mode = 0x0200;
    psyqo::SPU::dmaWrite(kLoopAddr, kLoopSample, sizeof(kLoopSample));

    unsigned repeated = 0, freeLost = 0, halvesLost = 0, silencedLost = 0, notQuiet = 0;
    for (unsigned run = 0; run < kRuns; run++) {
        quiet(run);
        notQuiet += 24 - lost(0xffffff);
        uint32_t mask = 0;
        for (unsigned i = 0; i < 24; i++) {
            const uint32_t channel = psyqo::SPU::getNextFreeChannel();
            if ((channel >= 24) || ((mask >> channel) & 1)) {
                repeated++;
                continue;
            }
            mask |= 1 << channel;
            play(channel);
        }
        freeLost += lost(mask);

        quiet(run);
        notQuiet += 24 - lost(0xffffff);
        for (const unsigned channel : {3, 15, 16, 23}) play(channel);
        halvesLost += lost((1 << 3) | (1 << 15) | (1 << 16) | (1 << 23));

        quiet(run);
        notQuiet += 24 - lost(0xffffff);
        play(7);
        play(9);
        waitTicks(1000);
        psyqo::SPU::silenceChannels((1 << 7) | (1 << 9));
        waitTicks(run * 4);
        play(9);
        silencedLost += lost(1 << 9);
    }
    ramsyscall_printf("free: %d of %d channels handed out twice, %d lost\n", repeated, 24 * kRuns, freeLost);
    ramsyscall_printf("halves: %d of %d channels lost\n", halvesLost, 4 * kRuns);
    ramsyscall_printf("silenced: %d of %d channels lost\n", silencedLost, kRuns);
    ramsyscall_printf("%d channels heard after a key-off\n", notQuiet);
    if (notQuiet || repeated || freeLost || halvesLost || silencedLost) {
        ramsyscall_printf("CHANNELS LOST\n");
        finish(1);
    }
    ramsyscall_printf("All SPU key-on checks passed\n");
    finish(0);
}

int main() { return app.run(); }
