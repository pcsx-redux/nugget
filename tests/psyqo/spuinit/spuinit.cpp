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

// The voice state SPU::initialize() leaves behind, which is what
// getNextFreeChannel() reads: a voice counts as free when its current ADSR
// volume (ENVX) is 0.
//
//   boot      the kernel's own initialize(), read in the first frame
//   irq       the SPU interrupt, SPUCNT bit 6, is off then: nothing set its address
//   settle    initialize() again, then ENVX of all 24 voices polled for 10 ms
//             on root counter 2; every voice has to reach 0 and stay there
//   control   a silent looping sample keyed on with a sustain level of max
//             on the free channel: ENVX has to rise and the next free channel
//             has to move on, so the instrument can see a busy voice; then
//             the voice is keyed off and has to read free again
//
// The ADSR registers as the BIOS left them are printed first, since
// initialize() does not write them.
//
// Exit codes: 0 pass, 1 a voice left busy or the interrupt on, 2 the control
// failed, so the other checks mean nothing.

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
alignas(4) constexpr uint8_t kLoopSample[16] = {0x00, 0b111, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
// Attack rate 0, sustain level 15, sustain rate 7Fh increasing (held), release rate 0.
constexpr uint32_t kHoldAdsr = 0x1fc0000f;

class SpuInitTest final : public psyqo::Application {
    void prepare() override;
    void createScene() override;
};

class TestScene final : public psyqo::Scene {
    void frame() override;
};

struct HandlerQueues {
    HandlerQueues() {
        m_table = *reinterpret_cast<volatile uint32_t *volatile *>(0x80000100);
        m_size = *reinterpret_cast<volatile uint32_t *>(0x80000104) / sizeof(uint32_t);
        if (m_size > 8) m_size = 8;
        for (unsigned i = 0; i < m_size; i++) m_saved[i] = m_table[i];
    }
    void restore() {
        for (unsigned i = 0; i < m_size; i++) m_table[i] = m_saved[i];
    }
    volatile uint32_t *m_table;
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

SpuInitTest app;
TestScene scene;

uint32_t endx() { return HW_U16(0x1f801d9c) | (uint32_t(HW_U16(0x1f801d9e)) << 16); }

// Bitmask of the voices whose ENVX is not 0, and the largest ENVX seen.
uint32_t busyVoices(uint16_t &maxEnvx) {
    uint32_t mask = 0;
    maxEnvx = 0;
    for (unsigned v = 0; v < 24; v++) {
        uint16_t e = SPU_VOICES[v].currentVolume;
        if (e != 0) mask |= 1u << v;
        if (e > maxEnvx) maxEnvx = e;
    }
    return mask;
}

void printEnvx(const char *name) {
    ramsyscall_printf("%-8s envx", name);
    for (unsigned v = 0; v < 24; v++) ramsyscall_printf(" %04x", SPU_VOICES[v].currentVolume);
    ramsyscall_printf("\n%-8s endx %06x  next free %d\n", name, endx(), (int)psyqo::SPU::getNextFreeChannel());
}

// Root counter 2 at sysclk/8: 4.2 ticks per microsecond, 15.5 ms per wrap.
void startClock() {
    COUNTERS[2].mode = 0x0200;
    COUNTERS[2].value = 0;
}
uint32_t clockUs() { return (uint32_t(COUNTERS[2].value) * 8 * 100) / 3387; }

void waitUs(uint32_t us) {
    startClock();
    while (clockUs() < us);
}

}  // namespace

void SpuInitTest::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::NTSC)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
}

void SpuInitTest::createScene() { pushScene(&scene); }

void TestScene::frame() {
    unsigned failures = 0;

    ramsyscall_printf("adsr lo/hi as left before initialize():\n");
    for (unsigned v = 0; v < 24; v++) {
        ramsyscall_printf(" %04x/%04x", SPU_VOICES[v].adsrLo, SPU_VOICES[v].adsrHi);
        if ((v & 7) == 7) ramsyscall_printf("\n");
    }

    printEnvx("boot");
    uint16_t maxEnvx;
    uint32_t busy = busyVoices(maxEnvx);
    uint32_t next = psyqo::SPU::getNextFreeChannel();
    bool pass = busy == 0 && next == 0;
    if (!pass) failures++;
    ramsyscall_printf("boot: busy %06x max envx %04x next free %d  %s\n", busy, maxEnvx, (int)next,
                      pass ? "PASS" : "FAIL");

    const uint16_t control = SPU_CTRL;
    pass = (control & 0x0040) == 0;
    if (!pass) failures++;
    ramsyscall_printf("irq: SPUCNT %04x  %s\n", control, pass ? "PASS" : "FAIL");

    // Poll for 10 ms after a fresh initialize(): when the last busy voice
    // dropped to 0, and whether any rose again afterwards.
    psyqo::SPU::initialize();
    startClock();
    uint32_t firstIdle = 0xffffffff, lastBusy = 0, peak = 0, samples = 0;
    // Voices read 0 until the key on is serviced, so an idle stretch only
    // counts once some voice has been seen busy.
    bool seenBusy = false, rose = false;
    uint32_t t;
    uint16_t envx0[8];
    unsigned envx0Count = 0;
    while ((t = clockUs()) < 10000) {
        busy = busyVoices(maxEnvx);
        if (maxEnvx > peak) peak = maxEnvx;
        if (busy != 0) {
            if (seenBusy && firstIdle != 0xffffffff) rose = true;
            seenBusy = true;
            lastBusy = t;
            firstIdle = 0xffffffff;
        } else if (firstIdle == 0xffffffff) {
            firstIdle = t;
        }
        if (envx0Count < 8 && (samples % 64) == 0) envx0[envx0Count++] = SPU_VOICES[0].currentVolume;
        samples++;
    }
    ramsyscall_printf("settle: %d polls, peak envx %04x, last busy at %dus, idle since %dus, rose again %d\n",
                      (int)samples, peak, (int)lastBusy, firstIdle == 0xffffffff ? -1 : (int)firstIdle, (int)rose);
    ramsyscall_printf("settle: voice 0 envx every 64 polls:");
    for (unsigned i = 0; i < envx0Count; i++) ramsyscall_printf(" %04x", envx0[i]);
    ramsyscall_printf("\n");
    printEnvx("settle");
    busy = busyVoices(maxEnvx);
    next = psyqo::SPU::getNextFreeChannel();
    pass = busy == 0 && next == 0 && firstIdle != 0xffffffff && !rose;
    if (!pass) failures++;
    ramsyscall_printf("settle: busy %06x next free %d  %s\n", busy, (int)next, pass ? "PASS" : "FAIL");

    // Control. Key it on whichever channel reads free, so it still runs when
    // initialize() leaves voices busy.
    psyqo::SPU::dmaWrite(kLoopAddr, kLoopSample, sizeof(kLoopSample));
    uint32_t ch = next == psyqo::SPU::NO_FREE_CHANNEL ? 0 : next;
    psyqo::SPU::ChannelPlaybackConfig config;
    config.sampleRate.value = 0x1000;
    config.volumeLeft = 0;
    config.volumeRight = 0;
    config.adsr = kHoldAdsr;
    psyqo::SPU::playADPCM(ch, kLoopAddr, config, true);
    waitUs(2000);
    uint16_t on = SPU_VOICES[ch].currentVolume;
    uint32_t nextOn = psyqo::SPU::getNextFreeChannel();
    bool controlOn = on != 0 && nextOn != ch;
    if (ch < 16) {
        SPU_KEY_OFF_LOW = 1 << ch;
    } else {
        SPU_KEY_OFF_HIGH = 1 << (ch - 16);
    }
    waitUs(2000);
    uint16_t off = SPU_VOICES[ch].currentVolume;
    uint32_t nextOff = psyqo::SPU::getNextFreeChannel();
    bool controlOff = off == 0 && (busy != 0 || nextOff == ch);
    ramsyscall_printf("control: channel %d keyed on envx %04x next free %d, keyed off envx %04x next free %d  %s\n",
                      (int)ch, on, (int)nextOn, off, (int)nextOff, controlOn && controlOff ? "PASS" : "FAIL");

    if (!controlOn || !controlOff) {
        ramsyscall_printf("CONTROL FAILED\n");
        finish(2);
    }
    if (failures != 0) {
        ramsyscall_printf("CHECKS FAILED\n");
        finish(1);
    }
    ramsyscall_printf("All SPU initialize checks passed\n");
    finish(0);
}

int main() { return app.run(); }
