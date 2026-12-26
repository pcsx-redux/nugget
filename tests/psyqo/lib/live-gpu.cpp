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

#include "live-gpu.hh"

#include "psyqo/primitives/rectangles.hh"

using namespace psyqo;

namespace {

class LiveApplication : public Application {};
LiveApplication s_app;

// GPU::flip() is private, but an explicit instantiation may name it.
void (GPU::*flipMember())();
template <void (GPU::*member)()>
struct Expose {
    friend void (GPU::*flipMember())() { return member; }
};
template struct Expose<&GPU::flip>;

// The tables psyqo::Kernel::Internal::prepare() empties, and the interrupt mask.
struct KernelTables {
    struct Table {
        uint8_t* data;
        uint32_t size;
    };
    static constexpr uint32_t c_handlers = 64;
    static constexpr uint32_t c_events = 2048;
    static Table& table(uintptr_t address) {
        asm("" : "+r"(address));
        return *reinterpret_cast<Table*>(address);
    }

    void save() {
        Kernel::assert((table(0x100).size <= c_handlers) && (table(0x120).size <= c_events), "Kernel tables too big");
        __builtin_memcpy(handlers, table(0x100).data, table(0x100).size);
        __builtin_memcpy(events, table(0x120).data, table(0x120).size);
        mask = IMASK;
    }
    void load() {
        __builtin_memcpy(table(0x100).data, handlers, table(0x100).size);
        __builtin_memcpy(table(0x120).data, events, table(0x120).size);
        IMASK = mask;
    }

    uint8_t handlers[c_handlers];
    uint8_t events[c_events];
    uint32_t mask;
};

KernelTables s_outside, s_live;
bool s_started = false;

}  // namespace

GPU& LiveGPU::gpu() { return s_app.gpu(); }
void LiveGPU::flip() { (gpu().*flipMember())(); }

GPU::Configuration LiveGPU::config(GPU::Interlace interlace) {
    GPU::Configuration config;
    config.set(GPU::Resolution::W320)
        .set(GPU::VideoMode::NTSC)
        .set(GPU::ColorMode::C15BITS)
        .set(interlace)
        .set(GPU::MiscSetting::KEEP_VRAM);
    return config;
}

LiveGPU::LiveGPU() : m_status(Kernel::Internal::getCop0Status()) {
    Kernel::fastEnterCriticalSection();
    s_outside.save();
    if (s_started) {
        s_live.load();
        Kernel::fastLeaveCriticalSection();
        return;
    }
    s_started = true;
    Kernel::Internal::prepare(s_app);
    gpu().initialize(config());
    Prim::Rectangle first(Color{{.r = 0, .g = 0, .b = 0xf8}});
    first.position = {{.x = 40, .y = 60}};
    first.size = {{.w = 4, .h = 4}};
    gpu().sendPrimitive(first);
    s_firstPixel = readPixel(41, 61);
    Kernel::fastLeaveCriticalSection();
}

LiveGPU::~LiveGPU() {
    gpu().waitReady();
    Kernel::fastEnterCriticalSection();
    s_live.save();
    s_outside.load();
    Kernel::Internal::setCop0Status(m_status);
}

uint16_t LiveGPU::readPixel(int16_t x, int16_t y) {
    // GP0(C0h) for two pixels, once the GPU is done with what it was sent.
    while ((Hardware::GPU::Ctrl & uint32_t(0x14000000)) != uint32_t(0x14000000));
    Hardware::GPU::Ctrl = 0x04000000;
    GPU::sendRaw(0xc0000000);
    GPU::sendRaw((uint32_t(y) << 16) | uint32_t(x));
    GPU::sendRaw((1u << 16) | 2u);
    while ((Hardware::GPU::Ctrl & uint32_t(0x08000000)) == 0);
    uint32_t pixels = Hardware::GPU::Data;
    Hardware::GPU::Ctrl = 0x04000001;
    return pixels;
}
