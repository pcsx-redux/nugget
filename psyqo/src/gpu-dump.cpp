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

#include <stdint.h>

#include "common/kernel/pcdrv.h"
#include "psyqo/gpu.hh"
#include "psyqo/kernel.hh"

namespace {

// A BMP file starts with this, less the two bytes of its signature.
struct Header {
    uint32_t fileSize;
    uint32_t reserved = 0;
    uint32_t pixelsOffset = sizeof(Header) + 2;
    uint32_t infoSize = 40;
    int32_t width;
    int32_t height;
    uint16_t planes = 1;
    uint16_t bitsPerPixel;
    uint32_t compression = 0;
    uint32_t pixelsSize;
    uint32_t resolution[2] = {2835, 2835};  // 72 DPI
    uint32_t colors[2] = {0, 0};
};
static_assert(sizeof(Header) == 52);

bool write(int fd, const void* data, int size) { return PCwrite(fd, data, size) == size; }

}  // namespace

bool psyqo::GPU::dumpDisplayPCDRV(const char* path) { return dumpPCDRV(path, getDisplayRegion(), m_24bits); }

bool psyqo::GPU::dumpVRAMPCDRV(const char* path, Rect region) { return dumpPCDRV(path, region, false); }

bool psyqo::GPU::dumpPCDRV(const char* path, Rect region, bool as24bits) {
    constexpr unsigned c_pixels = 2048;
    const unsigned width = region.size.w;
    const unsigned height = region.size.h;
    Kernel::assert((width - 1 < 1024) && (height - 1 < 512), "dumpPCDRV: bad region");
    // The rows of the file are multiples of 4 bytes, so an odd width takes the
    // pixels of the next column along.
    const unsigned stride = (width + 1) & ~1;

    Header header;
    header.pixelsSize = stride * height * 2;
    header.fileSize = header.pixelsOffset + header.pixelsSize;
    header.width = as24bits ? width * 2 / 3 : width;
    header.height = -int32_t(height);  // The first row is the top one.
    header.bitsPerPixel = as24bits ? 24 : 16;

    waitChainIdle();
    if (PCinit() < 0) return false;
    const int fd = PCcreat(path, 0);
    if (fd < 0) return false;
    bool ok = write(fd, "BM", 2) && write(fd, &header, sizeof(header));

    alignas(4) uint16_t pixels[c_pixels];
    const unsigned rows = c_pixels / stride;
    for (unsigned y = 0; ok && (y < height); y += rows) {
        Rect part = region;
        part.pos.y += y;
        part.size.w = stride;
        if (rows < height - y) {
            part.size.h = rows;
        } else {
            part.size.h = height - y;
        }
        downloadFromVRAM(pixels, part);
        const unsigned count = stride * part.size.h;
        // The file has blue in the lowest bits, the VRAM has red there.
        if (as24bits) {
            uint8_t* const bytes = reinterpret_cast<uint8_t*>(pixels);
            for (unsigned i = 0; i < count * 2; i += 3) eastl::swap(bytes[i], bytes[i + 2]);
        } else {
            for (unsigned i = 0; i < count; i++) {
                const uint16_t p = pixels[i];
                pixels[i] = (p & 0x83e0) | ((p >> 10) & 0x1f) | ((p & 0x1f) << 10);
            }
        }
        ok = write(fd, pixels, count * 2);
    }
    return (PCclose(fd) >= 0) && ok;
}
