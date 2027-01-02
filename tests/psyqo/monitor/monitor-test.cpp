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

// The monitor inside a program that has taken over the kernel. What it does is
// chosen by s_config, which check.py patches in the ps-exe: the calls main
// makes, in their order, then what to run. As built, it uses files on the host,
// prints, and exits with the number of failed checks:
//
//   psxmon run monitor-test.ps-exe --pcdrv <directory>

#include "psyqo/monitor.hh"

#include <stdint.h>

#include "common/hardware/counters.h"
#include "common/kernel/pcdrv.h"
#include "common/syscalls/syscalls.h"
#include "psyqo/application.hh"
#include "psyqo/font.hh"
#include "psyqo/fragments.hh"
#include "psyqo/gpu.hh"
#include "psyqo/hardware/cpu.hh"
#include "psyqo/hardware/gpu.hh"
#include "psyqo/host-link.hh"
#include "psyqo/kernel.hh"
#include "psyqo/primitives/misc.hh"
#include "psyqo/scene.hh"

// After psyqo, whose names the macros of hwregs.h would replace.
#include "common/hardware/hwregs.h"
#include "common/hardware/sio.h"

// What check.py reads and writes while the program is stopped.
extern "C" {
volatile uint32_t g_frames = 0;
volatile uint32_t g_leave = 0;
uint32_t g_scratch[4];
// One function per line of the instruction cache.
uint32_t g_code[256][4] __attribute__((aligned(4096)));
}

namespace {

// d: the SIO1 driver, f: the FT232H one, for a Power Replay, m: the monitor, c:
// crash report, s: stop, v: capture of the VRAM, h: crash screen, t: takeover,
// 9: SIO1 already in use at reload 9, 4: a break handler of its own for
// category 4. After d, a fake driver over it, b: always has data until the
// first STOPPED is out, i: receives most of a STOP during that frame, w: can
// stop taking data.
const volatile char s_config[32] = "MONITOR-CONFIG=dmcst:files";
constexpr unsigned c_calls = 15;

class MonitorTest final : public psyqo::Application {
    void prepare() override;
    void createScene() override;
};

class MonitorScene final : public psyqo::Scene {
    void frame() override;
};

MonitorTest app;
MonitorScene scene;

const psyqo::HostLink::Driver* s_real;
bool s_babble = false;
bool s_wedged = false;
bool s_interruptible = false;
unsigned s_polls = 0;
// What 8 bytes of FIFO keep of a STOP frame: the last byte replaces the eighth.
constexpr uint8_t c_stop[] = {0x00, 0xaa, 0x55, 0x0b, 0x00, 0x00, 0x00, 0x00};
bool s_inject = false;
unsigned s_injected = sizeof(c_stop);
// Bytes sent of the first frame, a STOPPED of 25 bytes.
unsigned s_sent = 0;

constexpr psyqo::HostLink::Driver c_fake = {
    .init = []() {},
    .hasData = []() { return s_babble || (s_injected < sizeof(c_stop)) || s_real->hasData(); },
    .get = []() -> uint8_t {
        if (s_babble) return 'x';
        if (s_injected < sizeof(c_stop)) return c_stop[s_injected++];
        return s_real->get();
    },
    .hasRoom =
        []() {
            s_polls++;
            if (psyqo::Kernel::Internal::getCop0Status() & 1) s_interruptible = true;
            return !s_wedged && s_real->hasRoom();
        },
    .put =
        [](uint8_t b) {
            if (s_sent || (b == 0)) s_sent++;
            if (s_inject && (s_sent == 12)) s_injected = 0;
            if (s_sent == 25) s_babble = s_inject = false;
            s_real->put(b);
        },
    .rxOpen = []() { s_real->rxOpen(); },
    .rxClose = []() { s_real->rxClose(); },
};

void installFake() {
    s_real = psyqo::HostLink::get();
    psyqo::HostLink::install(&c_fake);
}

int s_failures = 0;

void check(bool ok, const char* what) {
    ramsyscall_printf("%s: %s\n", ok ? "ok" : "WRONG", what);
    if (!ok) s_failures++;
}

// Over two of the monitor's 8 KiB frames, and an odd size.
constexpr int c_size = 20001;
uint8_t s_out[c_size];
uint8_t s_in[c_size + 1];

void files() {
    static const char c_name[] = "monitor-test.bin";
    check(PCinit() == 0, "PCinit");
    check(PCopen("no/such/file", 0, 0) < 0, "PCopen of a file that is not there");
    int fd = PCcreat(c_name, 0);
    check(fd >= 0, "PCcreat");
    for (int i = 0; i < c_size; i++) s_out[i] = (i * i) >> 3;
    check(PCwrite(fd, s_out, c_size) == c_size, "PCwrite");
    check(PCwrite(fd, s_out, 0) == 0, "PCwrite of nothing");
    check(PClseek(fd, 0, PCDRV_SEEK_END) == c_size, "PClseek to the end");
    check(PClseek(fd, 0, PCDRV_SEEK_SET) == 0, "PClseek to the start");
    s_in[c_size] = 0x5a;
    check(PCread(fd, s_in, c_size) == c_size, "PCread");
    check(__builtin_memcmp(s_in, s_out, c_size) == 0, "what PCread got");
    check(s_in[c_size] == 0x5a, "the byte after it");
    check(PCread(fd, s_in, 16) == 0, "PCread at the end");
    check(PClseek(fd, 12345, PCDRV_SEEK_SET) == 12345, "PClseek");
    check((PCread(fd, s_in, 3) == 3) && (__builtin_memcmp(s_in, s_out + 12345, 3) == 0), "PCread of 3 bytes");
    check(PCclose(fd) == 0, "PCclose");
    check(PCread(fd, s_in, 1) < 0, "PCread of a closed file");
}

void text() {
    ramsyscall_printf("printf %d %s\n", -12, "abc");
    syscall_write(1, "write\0 with a zero\n", 19);
    syscall_puts("puts\n");
}

// A PCinit with known registers around it, some of which the host changes.
void registers() {
    register uint32_t t0 asm("t0") = 0x11110008;
    register uint32_t t9 asm("t9") = 0x11110019;
    register uint32_t s0 asm("s0") = 0x11110010;
    uint32_t hi, lo;
    asm volatile(
        "mthi %1\n"
        "mtlo %0\n"
        "break 0, 0x101\n"
        "mfhi %3\n"
        "mflo %4\n"
        : "+r"(t0), "+r"(t9), "+r"(s0), "=&r"(hi), "=&r"(lo)
        :
        : "v0", "v1", "hi", "lo", "memory");
    ramsyscall_printf("t0 %08x t9 %08x s0 %08x hi %08x lo %08x\n", t0, t9, s0, hi, lo);
}

// A link that takes nothing: text is given up after a while, then at once.
void stall() {
    s_wedged = true;
    s_polls = 0;
    s_interruptible = false;
    uint32_t start = app.gpu().getLiveFrameCount();
    syscall_write(1, "lost\n", 5);
    uint32_t frames = app.gpu().getLiveFrameCount() - start;
    unsigned first = s_polls;
    s_polls = 0;
    syscall_write(1, "lost\n", 5);
    unsigned second = s_polls;
    s_wedged = false;
    ramsyscall_printf("polls: %d in %d frames, then %d\n", first, frames, second);
    check(first > 1000, "the first text waits");
    check((frames >= 2) && (frames <= 20), "for about a tenth of a second");
    check(second == 1, "the next one does not");
    check(!s_interruptible, "no interrupt between hasRoom and put");
}

// The host writes other code over what is in the instruction cache.
void newCode() {
    for (auto& line : g_code) {
        line[0] = 0x03e00008;  // jr $ra
        line[1] = 0x24020001;  // li $v0, 1
    }
    psyqo::Kernel::flushCache();
    auto sum = []() {
        unsigned r = 0;
        for (auto& line : g_code) r += reinterpret_cast<unsigned (*)()>(line)();
        return r;
    };
    check(sum() == 256, "the first code");
    PCinit();
    check(sum() == 512, "the code from the host");
}

void callFromInterrupt() {
    psyqo::Kernel::queueIRQHandler(psyqo::Kernel::IRQ::Timer2, []() { PCinit(); });
    COUNTERS[2].mode = 0;
    COUNTERS[2].target = 0x1000;
    COUNTERS[2].mode = 0x18;
    psyqo::Hardware::CPU::IMask.set(psyqo::Hardware::CPU::IRQ::Timer2);
    while (true) asm volatile("");
}

// A host in the program itself, for a console whose own host does not know the
// commands: STOP, GET_DISPLAY, READ_VRAM of what draw() put at 512,0, and CONT.
constexpr uint8_t c_script[] = {
    0x00, 0xaa, 0x55, 0x0b, 0x00, 0x00, 0x00, 0x0b, 0x00, 0x16, 0x00,  // STOP
    0x00, 0xaa, 0x55, 0x0f, 0x00, 0x00, 0x00, 0x0f, 0x00, 0x1e, 0x00,  // GET_DISPLAY
    0x00, 0xaa, 0x55, 0x0e, 0x00, 0x04, 0x00, 0x00, 0x02, 0x00, 0x00, 0x40, 0x00, 0x50, 0x00,
    0xa2, 0x02, 0x38, 0x09, 0x00, 0xaa, 0x55, 0x0a, 0x00, 0x00, 0x00, 0x0a, 0x00, 0x14, 0x00,  // CONT
};
constexpr unsigned c_stopSize = 11;
// The answers: STOPPED, the display, 8192 and 2048 bytes of pixels, and ACK.
constexpr unsigned c_answerSizes[] = {25, 27, 8207, 2063, 11};
constexpr unsigned c_answerSize = 25 + 27 + 8207 + 2063 + 11;
unsigned s_scriptAt = 0;
unsigned s_answered = 0;
uint8_t s_answer[c_answerSize];

constexpr psyqo::HostLink::Driver c_ownHost = {
    .init = []() {},
    // Once the STOP is in, a command only comes when the monitor waits for it.
    .hasData = []() { return s_scriptAt < c_stopSize; },
    .get = []() { return c_script[s_scriptAt++]; },
    .hasRoom = []() { return true; },
    .put =
        [](uint8_t b) {
            if (s_answered < c_answerSize) s_answer[s_answered] = b;
            s_answered++;
        },
    .rxOpen = []() {},
    .rxClose = []() {},
};

void checkAnswers() {
    check(s_scriptAt == sizeof(c_script), "all of the script was read");
    check(s_answered == c_answerSize, "the size of the answers");
    static constexpr uint8_t c_types[] = {0x81, 0x41, 0x41, 0x41, 0x40};
    const uint8_t* frame = s_answer;
    unsigned pixel = 0;
    bool types = true, pixels = true;
    for (unsigned i = 0; i < 5; i++) {
        types &= (frame[0] == 0) && (frame[1] == 0xaa) && (frame[2] == 0x55) && (frame[3] == c_types[i]);
        if ((i == 2) || (i == 3)) {
            for (unsigned at = 11; at < c_answerSizes[i] - 4; at += 2) {
                pixels &= (frame[at] | (frame[at + 1] << 8)) == ((pixel++ * 13) & 0xffff);
            }
        }
        frame += c_answerSizes[i];
    }
    check(types, "the frames");
    check(pixels && (pixel == 64 * 80), "the pixels");
    // After the header and the byte count: x, y, 320 and 240.
    const uint8_t* display = s_answer + c_answerSizes[0] + 11;
    check((display[0] | display[1] | display[2] | (display[3] & 0xfe)) == 0, "the place of the display");
    check((display[4] == 0x40) && (display[5] == 1) && (display[6] == 240) && (display[7] == 0), "and its size");
}

// Pixels for the host to read at 512,0, and the whole frame in one color. It
// is sent when the next frame starts, for the buffer that is drawn to then.
void draw() {
    if (g_frames == 1) {
        static uint16_t s_pixels[64 * 80];
        for (unsigned i = 0; i < 64 * 80; i++) s_pixels[i] = i * 13;
        app.gpu().waitChainIdle();
        app.gpu().uploadToVRAM(s_pixels, {{{{.x = 512, .y = 0}}}, {{{.x = 64, .y = 80}}}});
    }
    static psyqo::Fragments::SimpleFragment<psyqo::Prim::FastFill> s_fills[2];
    auto& fill = s_fills[app.gpu().getParity()];
    app.gpu().getNextClear(fill.primitive, {{uint8_t(g_frames << 3), uint8_t((g_frames >> 5) << 3), 0x80}});
    app.gpu().chain(fill);
}

// CPU cycles that the frame callbacks take: registerStop's, with nothing received.
void frameCost() {
    psyqo::Kernel::fastEnterCriticalSection();
    COUNTERS[2].mode = 0;
    unsigned cycles[3];
    for (auto& c : cycles) {
        uint16_t before = COUNTERS[2].value;
        psyqo::Kernel::Internal::beginFrame();
        c = uint16_t(COUNTERS[2].value - before);
    }
    psyqo::Kernel::fastLeaveCriticalSection();
    ramsyscall_printf("frame callbacks: %d cycles, then %d, %d\n", cycles[0], cycles[1], cycles[2]);
}

}  // namespace

void MonitorTest::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
}

void MonitorTest::createScene() {
    // For the crash screen.
    static psyqo::Font<> s_font;
    s_font.uploadSystemFont(gpu());
    pushScene(&scene);
}

void MonitorScene::frame() {
    if (g_frames == 0) ramsyscall_printf("monitor-test\n");
    g_frames = g_frames + 1;
    unsigned run = c_calls;
    while (s_config[run++] != ':');
    const char first = s_config[run], second = s_config[run + 1];
    // "stop" runs until the host says so.
    if ((first == 's') && (second == 't')) {
        if (!g_leave) return;
    }
    // "vram" does too. Each frame has a color of its own.
    if ((first == 'v') && !g_leave) {
        draw();
        return;
    }
    // "late" as well, but does nothing for 7 seconds first.
    if (first == 'l') {
        draw();
        const uint32_t start = app.gpu().getLiveFrameCount();
        while ((g_frames == 30) && ((app.gpu().getLiveFrameCount() - start) < 420));
        return;
    }
    // "own" is its own host, between frames 5 and 6.
    if (first == 'o') {
        draw();
        if (g_frames == 5) {
            s_real = psyqo::HostLink::get();
            psyqo::HostLink::install(&c_ownHost);
        }
        if (g_frames < 6) return;
        psyqo::HostLink::install(s_real);
        checkAnswers();
    }
    switch (first) {
        case 'f':
            files();
            break;
        case 't':
            text();
            break;
        case 'w':
            stall();
            break;
        case 'n':
            newCode();
            break;
        case 'p':  // a PCDRV call per frame
            PCinit();
            for (unsigned i = 0; i < 20000; i++) asm volatile("");
            if (!g_leave) return;
            break;
        case 'g':  // goes on for a while before the first call
            if (g_frames < 10) return;
            PCinit();
            break;
        case 'k':
            psyqo::Kernel::assert(false, "a failed assert");
        case 'h':  // half a command to the GPU, a triangle without its corners
            app.gpu().waitReady();
            psyqo::Hardware::GPU::Data = 0x20000000;
            psyqo::Kernel::assert(false, "in the middle of a GPU command");
        case 'u': {  // an upload that is still running at the call
            static uint16_t s_pixels[256 * 256];
            for (unsigned i = 0; i < 256 * 256; i++) s_pixels[i] = i * 13;
            static volatile bool s_done = false;
            app.gpu().uploadToVRAM(
                s_pixels, {{{{.x = 512, .y = 0}}}, {{{.x = 256, .y = 256}}}}, []() { s_done = true; },
                psyqo::DMA::FROM_ISR);
            check(!s_done, "the upload is still running");
            PCinit();
            while (!s_done);
            break;
        }
        case 'r':
            registers();
            break;
        case 'i':
            callFromInterrupt();
            break;
        case 'c':
            frameCost();
            break;
        case 'a': {  // address error
            register uint32_t s1 asm("s1") = 0x11110011;
            asm volatile("lw $zero, 1(%0)\nnop" : : "r"(g_scratch), "r"(s1) : "memory");
            break;
        }
        case 'b':  // break
            asm volatile("break 5, 3" ::: "memory");
            break;
        case 'e':  // exit
            PCexit(42);
    }
    ramsyscall_printf("monitor-test: %d failed\n", s_failures);
    PCexit(s_failures);
}

int main() {
    for (unsigned i = c_calls; s_config[i] != ':'; i++) {
        switch (s_config[i]) {
            case '9':
                SIOS[1].ctrl = SIO_CTRL_IR;
                SIOS[1].baudRate = 9;
                SIOS[1].mode = 0x4e;
                SIOS[1].ctrl = SIO_CTRL_TXEN;
                break;
            case 'd':
                psyqo::installSIO1Driver();
                break;
            case 'f':
                psyqo::installFT232HDriver(psyqo::FT232HBoards::c_powerReplay);
                break;
            case 'b':
                s_babble = true;
                installFake();
                break;
            case 'i':
                s_inject = true;
                installFake();
                break;
            case 'w':
                installFake();
                break;
            case '4':
                psyqo::Kernel::setBreakHandler(4, [](uint32_t) { return true; });
                break;
            case 'm':
                psyqo::Monitor::install();
                break;
            case 'c':
                psyqo::Monitor::registerCrashReport();
                break;
            case 's':
                psyqo::Monitor::registerStop();
                break;
            case 'v':
                psyqo::Monitor::registerVRAMCapture();
                break;
            case 'h':
                psyqo::Kernel::installCrashHandler();
                break;
            case 't':
                psyqo::Kernel::takeOverKernel();
                break;
        }
    }
    return app.run();
}
