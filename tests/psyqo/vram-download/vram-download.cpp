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

// GPU::downloadFromVRAM(), GPU::getDisplayRegion() and the picture dumps.
//
// The downloads are compared with what uploadToVRAM() put there, for sizes
// that make different DMA block counts, an odd number of pixels included. The
// words around the buffer hold a marker, to catch a transfer of the wrong
// length. The display region is checked by drawing: each frame is cleared to
// a color of its own, so the region has to hold that of the frame on display.
//
// The dumps are read back from the host and compared with VRAM. That part
// needs a PCDRV host, and is skipped without one.

#include <stdint.h>

#include "common/hardware/pcsxhw.h"
#include "common/kernel/pcdrv-probe.h"
#include "common/kernel/pcdrv.h"
#include "common/syscalls/syscalls.h"
#include "psyqo/application.hh"
#include "psyqo/fragments.hh"
#include "psyqo/gpu.hh"
#include "psyqo/kernel.hh"
#include "psyqo/primitives/misc.hh"
#include "psyqo/scene.hh"
#include "psyqo/xprintf.h"

namespace {

using psyqo::GPU;
using psyqo::Rect;

constexpr uint16_t c_marker = 0x5aa5;
constexpr unsigned c_bufferPixels = 32768;
constexpr unsigned c_margin = 8;

class DownloadTest final : public psyqo::Application {
    void prepare() override;
    void createScene() override;
};

class TestScene final : public psyqo::Scene {
  public:
    void checkFirstDisplay();

  private:
    void frame() override;

    void transfers();
    void afterDrawing();
    void display();
    void dumps();
    bool checkFile(const char* name, Rect region, bool is24bits);
    void check(const char* name, bool pass);

    unsigned m_frame = 0;
    unsigned m_mode = 0;
    unsigned m_failures = 0;
    psyqo::Fragments::SimpleFragment<psyqo::Prim::FastFill> m_fills[2];
};

// psyqo's startup clears the BIOS exception handler queues and installs its
// own, which unhooks a resident debugger. The queue heads are saved before
// main, so before psyqo runs, and put back at exit.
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

// pcsx_exit ends the run on the emulator. On hardware it is a no-op, so
// follow it with PCexitBreak from common/kernel/pcdrv.h, which halts
// into the resident debugger with the code in $a0.
[[noreturn]] void finish(int code) {
    pcsx_exit(code);
    psyqo::Kernel::fastEnterCriticalSection();
    s_handlerQueues.restore();
    PCexitBreak(code);
    while (1);
}

DownloadTest app;
TestScene scene;
bool s_hasHost = false;

alignas(4) uint16_t s_source[c_bufferPixels];
alignas(4) uint16_t s_result[c_bufferPixels + 2 * c_margin];

Rect makeRect(int x, int y, int w, int h) { return Rect{int16_t(x), int16_t(y), int16_t(w), int16_t(h)}; }

void clearResult() {
    for (auto& pixel : s_result) pixel = c_marker;
}

// Whether s_result has these pixels, and the marker around them.
bool isResult(const uint16_t* expected, unsigned pixels) {
    for (unsigned i = 0; i < c_margin; i++) {
        if (s_result[i] != c_marker) return false;
    }
    for (unsigned i = 0; i < pixels; i++) {
        if (s_result[c_margin + i] != expected[i]) {
            ramsyscall_printf("pixel %d is %04x instead of %04x\n", i, s_result[c_margin + i], expected[i]);
            return false;
        }
    }
    // An odd number of pixels comes with one more.
    for (unsigned i = c_margin + ((pixels + 1) & ~1); i < c_bufferPixels + 2 * c_margin; i++) {
        if (s_result[i] != c_marker) {
            ramsyscall_printf("written after the end: %d\n", i - c_margin);
            return false;
        }
    }
    return true;
}

GPU::Configuration makeConfig(GPU::Resolution resolution, GPU::ColorMode colors, GPU::Interlace interlace) {
    GPU::Configuration config;
    config.set(resolution).set(GPU::VideoMode::NTSC).set(colors).set(interlace).set(GPU::MiscSetting::KEEP_VRAM);
    return config;
}

struct Mode {
    const char* name;
    GPU::Resolution resolution;
    GPU::ColorMode colors;
    GPU::Interlace interlace;
    int width, height;
};
constexpr Mode c_modes[] = {
    {"display region, 320x240", GPU::Resolution::W320, GPU::ColorMode::C15BITS, GPU::Interlace::PROGRESSIVE, 320, 240},
    {"display region, 368x240, 24 bits", GPU::Resolution::W368, GPU::ColorMode::C24BITS, GPU::Interlace::PROGRESSIVE,
     552, 240},
    {"display region, 640x480", GPU::Resolution::W640, GPU::ColorMode::C15BITS, GPU::Interlace::INTERLACED, 640, 480},
};
constexpr unsigned c_modeCount = sizeof(c_modes) / sizeof(c_modes[0]);

psyqo::Color frameColor(unsigned frame) { return {{uint8_t((frame & 7) << 3), 0, uint8_t((frame & 15) << 4)}}; }
uint16_t framePixel(unsigned frame) {
    const auto c = frameColor(frame);
    return (c.r >> 3) | ((c.g >> 3) << 5) | ((c.b >> 3) << 10);
}

uint32_t read32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }

}  // namespace

void DownloadTest::prepare() {
    gpu().initialize(makeConfig(c_modes[0].resolution, c_modes[0].colors, c_modes[0].interlace));
}

void DownloadTest::createScene() {
    scene.checkFirstDisplay();
    pushScene(&scene);
}

void TestScene::check(const char* name, bool pass) {
    if (!pass) m_failures++;
    ramsyscall_printf("%-44s %s\n", name, pass ? "PASS" : "FAIL");
}

// Before the first flip, the display is where initialize() put it.
void TestScene::checkFirstDisplay() {
    const Rect region = app.gpu().getDisplayRegion();
    check("display region before the first flip", (region.pos.x == 0) && (region.pos.y == 0));
}

void TestScene::transfers() {
    uint32_t seed = 1;
    for (auto& pixel : s_source) {
        seed = seed * 1103515245 + 12345;
        pixel = seed >> 16;
    }
    // Uploaded in one piece, 256 pixels wide.
    gpu().uploadToVRAM(s_source, makeRect(640, 0, 256, 128));

    static constexpr struct {
        int w, h;
    } c_sizes[] = {{256, 128}, {256, 1}, {256, 3}, {2, 1},   {1, 1},    {1, 2},
                   {3, 5},     {17, 3},  {63, 9},  {100, 7}, {255, 127}};
    static uint16_t s_expected[c_bufferPixels];
    for (const auto& size : c_sizes) {
        const int x = 256 - size.w, y = 128 - size.h;
        for (int i = 0; i < size.h; i++) {
            for (int j = 0; j < size.w; j++) s_expected[i * size.w + j] = s_source[(y + i) * 256 + x + j];
        }
        clearResult();
        gpu().downloadFromVRAM(s_result + c_margin, makeRect(640 + x, y, size.w, size.h));
        char name[48];
        snprintf(name, sizeof(name), "download %dx%d", size.w, size.h);
        check(name, isResult(s_expected, size.w * size.h));
    }

    clearResult();
    gpu().downloadFromVRAM(s_result + c_margin, makeRect(640, 0, 0, 16));
    gpu().downloadFromVRAM(s_result + c_margin, makeRect(640, 0, 16, 0));
    check("download of no pixels", isResult(nullptr, 0));

    static volatile bool s_done;
    for (auto when : {psyqo::DMA::FROM_ISR, psyqo::DMA::FROM_MAIN_LOOP}) {
        clearResult();
        s_done = false;
        gpu().downloadFromVRAM(s_result + c_margin, makeRect(640, 0, 256, 128), []() { s_done = true; }, when);
        const bool early = s_done;
        while (!s_done) gpu().pumpCallbacks();
        const bool good = !early && isResult(s_source, c_bufferPixels);
        check(when == psyqo::DMA::FROM_ISR ? "callback from the interrupt" : "callback from the main loop", good);
    }

    // The next upload, and the download of it.
    for (auto& pixel : s_source) pixel ^= 0xffff;
    gpu().uploadToVRAM(s_source, makeRect(640, 0, 256, 128));
    clearResult();
    gpu().downloadFromVRAM(s_result + c_margin, makeRect(640, 0, 256, 128));
    check("upload after a download", isResult(s_source, c_bufferPixels));
}

void TestScene::afterDrawing() {
    // More work than the FIFO holds, so the last fill is still queued.
    psyqo::Prim::FastFill fill;
    for (unsigned i = 0; i < 24; i++) {
        fill.setColor(frameColor(i));
        fill.rect = makeRect(512, 256, 256, 128);
        gpu().sendPrimitive(fill);
    }
    clearResult();
    gpu().downloadFromVRAM(s_result + c_margin, makeRect(512, 256, 256, 128));
    bool good = true;
    for (unsigned i = 0; i < c_bufferPixels; i++) good &= s_result[c_margin + i] == framePixel(23);
    check("download waits for the drawing", good);
}

// The last frame is being drawn, and the one before it is on display. In
// interlaced mode, there is one buffer, and a frame draws half of its rows.
void TestScene::display() {
    const auto& mode = c_modes[m_mode];
    const Rect region = gpu().getDisplayRegion();
    bool good = (region.size.w == mode.width) && (region.size.h == mode.height) && (region.pos.x == 0);
    const bool interlaced = mode.interlace == GPU::Interlace::INTERLACED;
    if (interlaced) {
        good &= region.pos.y == 0;
    } else {
        gpu().waitChainIdle();
        for (int row : {0, 100, 239}) {
            clearResult();
            gpu().downloadFromVRAM(s_result + c_margin, makeRect(region.pos.x, region.pos.y + row, 320, 1));
            for (unsigned i = 0; i < 320; i++) good &= s_result[c_margin + i] == framePixel(m_frame - 2);
        }
    }
    check(mode.name, good);
}

bool TestScene::checkFile(const char* name, Rect region, bool is24bits) {
    const int fd = PCopen(name, 0, 0);
    if (fd < 0) return false;
    uint8_t header[54];
    bool good = PCread(fd, header, sizeof(header)) == int(sizeof(header));
    const unsigned stride = (region.size.w + 1) & ~1;
    const unsigned size = stride * region.size.h * 2;
    good &= (header[0] == 'B') && (header[1] == 'M');
    good &= read32(header + 2) == size + sizeof(header);
    good &= read32(header + 10) == sizeof(header);
    good &= read32(header + 18) == uint32_t(is24bits ? region.size.w * 2 / 3 : region.size.w);
    good &= read32(header + 22) == uint32_t(-region.size.h);
    good &= read32(header + 26) == ((is24bits ? 24u : 16u) << 16 | 1);
    good &= read32(header + 34) == size;
    if (!good) ramsyscall_printf("%s: wrong header\n", name);
    for (int row = 0; good && (row < region.size.h); row++) {
        uint8_t* const line = reinterpret_cast<uint8_t*>(s_source);
        good = PCread(fd, line, stride * 2) == int(stride * 2);
        const Rect part = makeRect(region.pos.x, region.pos.y + row, region.size.w, 1);
        gpu().downloadFromVRAM(s_result, part);
        if (is24bits) {
            const uint8_t* const pixels = reinterpret_cast<const uint8_t*>(s_result);
            for (int i = 0; good && (i < region.size.w * 2); i++) good = line[i] == pixels[i + 2 - 2 * (i % 3)];
        } else {
            for (int i = 0; good && (i < region.size.w); i++) {
                const uint16_t inFile = s_source[i], inVRAM = s_result[i];
                good = ((inFile & 0x83e0) == (inVRAM & 0x83e0)) && ((inFile & 0x1f) == ((inVRAM >> 10) & 0x1f)) &&
                       (((inFile >> 10) & 0x1f) == (inVRAM & 0x1f));
            }
        }
        if (!good) ramsyscall_printf("%s: row %d differs\n", name, row);
    }
    good &= PCread(fd, header, 1) == 0;
    PCclose(fd);
    return good;
}

void TestScene::dumps() {
    if (!s_hasHost) {
        ramsyscall_printf("no PCDRV host, the dumps are not checked\n");
        // The emulator has one, with -pcdrv.
        if (pcsx_present()) m_failures++;
        return;
    }
    const auto& mode = c_modes[m_mode];
    const bool is24bits = mode.colors == GPU::ColorMode::C24BITS;
    // Something else than one color.
    const Rect region = gpu().getDisplayRegion();
    gpu().waitChainIdle();
    gpu().uploadToVRAM(s_source, makeRect(region.pos.x + 32, region.pos.y + 16, 256, 128));
    char name[16];
    snprintf(name, sizeof(name), "display%d.bmp", m_mode);
    check(name, gpu().dumpDisplayPCDRV(name) && checkFile(name, region, is24bits));
    if (m_mode != 0) return;
    // An odd width, and a height that is not a multiple of the rows it writes at once.
    check("part.bmp", gpu().dumpVRAMPCDRV("part.bmp", makeRect(641, 3, 75, 53)) &&
                          checkFile("part.bmp", makeRect(641, 3, 75, 53), false));
    check("vram.bmp", gpu().dumpVRAMPCDRV("vram.bmp") && checkFile("vram.bmp", makeRect(0, 0, 1024, 512), false));
    // The hosts of the consoles make the directories of a name, or leave them out.
    if (pcsx_present()) {
        check("a file that can't be created", !gpu().dumpDisplayPCDRV("no/such/directory/a.bmp"));
    }
}

void TestScene::frame() {
    auto& fill = m_fills[gpu().getParity()];
    if (m_frame == 3) {
        if (m_mode == 0) {
            ramsyscall_printf("psyqo GPU::downloadFromVRAM\n");
            transfers();
            afterDrawing();
        }
        display();
        dumps();
        if (++m_mode == c_modeCount) {
            if (m_failures == 0) {
                ramsyscall_printf("All VRAM download checks passed\n");
            } else {
                ramsyscall_printf("%d VRAM download check(s) FAILED\n", m_failures);
            }
            finish(m_failures == 0 ? 0 : 1);
        }
        const auto& mode = c_modes[m_mode];
        gpu().reinitialize(makeConfig(mode.resolution, mode.colors, mode.interlace));
        checkFirstDisplay();
        m_frame = 0;
    }
    // Sent when the frame after this one starts, for the buffer that is drawn to then.
    gpu().getNextClear(fill.primitive, frameColor(m_frame));
    gpu().chain(fill);
    m_frame++;
}

int main() {
    s_hasHost = PCprobe();
    return app.run();
}
