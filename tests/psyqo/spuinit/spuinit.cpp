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
//   cd        CD audio, SPUCNT bit 0, is on then, and both CD input volumes are
//             7FFFh, or a playback started later is silent
//   players   what the module players reset the SPU with leaves these three as
//             they were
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
// Exit codes: 0 pass, 1 a voice left busy, the interrupt on or CD audio off, 2 the control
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

extern "C" {
#include "modplayer/modplayer.h"
#include "players/psmplayer/psmplayer.h"
#include "players/spdplayer/spdplayer.h"
#include "players/xmplayer/xmplayer.h"
}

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

// The smallest songs and banks the players take: no notes and no samples.
alignas(4) uint8_t s_mod[1084 + 4 * 0x100];
alignas(4) uint8_t s_bank[32 + 128 * 16 + 16 * 32 + 512];
alignas(4) uint8_t s_xm[128];

void put(uint8_t *at, uint32_t value, unsigned bytes = 4) { __builtin_memcpy(at, &value, bytes); }

void buildSongs() {
    // 4 channels, and one pattern.
    s_mod[950] = 1;
    __builtin_memcpy(s_mod + 1080, "HIT4", 4);
    __builtin_memcpy(s_bank, "pBAV", 4);
    put(s_bank + 18, 1, 2);
    // One channel, and one pattern of 8 rows. The first has extended effect 2 with 15h, the noise clock, on it.
    __builtin_memcpy(s_xm, "PSXM", 4);
    auto song = reinterpret_cast<XMSongHeader *>(s_xm);
    song->version = 2;
    song->headerSize = 72;
    song->channels = song->speed = song->songLength = song->numPatterns = 1;
    song->bpm = 125;
    song->ordersOffset = 72;
    song->patternsOffset = 76;
    song->instrumentsOffset = song->samplesOffset = 84;
    auto pattern = reinterpret_cast<XMPatternEntry *>(s_xm + 76);
    pattern->offset = 84;
    pattern->rows = 8;
    static const uint8_t c_rows[] = {0xa0, 2, 0x15, 0, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80};
    pattern->size = sizeof(c_rows);
    __builtin_memcpy(s_xm + 84, c_rows, sizeof(c_rows));
}

struct Reset {
    const char *name;
    void (*run)();
    uint16_t control;  // without bit 0
};
const Reset c_resets[] = {
    {"MOD_Load", []() { MOD_LoadEx(reinterpret_cast<MODFileFormat *>(s_mod), nullptr); }, 0xc000},
    {"MOD_Silence", []() { MOD_Silence(); }, 0x8000},
    {"PSM_LoadBank", []() { PSM_LoadBank(s_bank, sizeof(s_bank)); }, 0xc080},
    {"PSM_Silence", []() { PSM_Silence(); }, 0xc080},
    {"SPD_Silence", []() { SPD_Silence(); }, 0xc000},
    {"XM_Load", []() { XM_Load(s_xm, nullptr); }, 0xc000},
    {"XM_Poll", []() { XM_Poll(); }, 0xd500},
    {"XM_Silence", []() { XM_Silence(); }, 0x8000},
};

unsigned checkPlayers() {
    unsigned failures = 0;
    buildSongs();
    // On at two volumes of the program's own, then off with them kept.
    for (uint16_t cd : {1, 0}) {
        SPU_VOL_CD_LEFT = 0x1234;
        SPU_VOL_CD_RIGHT = 0x2345;
        SPU_CTRL = 0xc000 | cd;
        for (auto &reset : c_resets) {
            reset.run();
            const uint16_t control = SPU_CTRL, left = SPU_VOL_CD_LEFT, right = SPU_VOL_CD_RIGHT;
            const bool pass = control == (reset.control | cd) && left == 0x1234 && right == 0x2345;
            if (!pass) failures++;
            ramsyscall_printf("players: %-12s SPUCNT %04x CD %04x %04x  %s\n", reset.name, control, left, right,
                              pass ? "PASS" : "FAIL");
            // Each one from the same start.
            SPU_VOL_CD_LEFT = 0x1234;
            SPU_VOL_CD_RIGHT = 0x2345;
            SPU_CTRL = (SPU_CTRL & ~1) | cd;
        }
    }
    return failures;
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

    const uint16_t left = SPU_VOL_CD_LEFT, right = SPU_VOL_CD_RIGHT;
    pass = (control & 1) && left == 0x7fff && right == 0x7fff;
    if (!pass) failures++;
    ramsyscall_printf("cd: SPUCNT %04x volumes %04x %04x  %s\n", control, left, right, pass ? "PASS" : "FAIL");

    failures += checkPlayers();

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
