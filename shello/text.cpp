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

#include "shello/text.hh"

#include "psyqo/hardware/gpu.hh"
#include "psyqo/primitives/misc.hh"

namespace shello {

// All of this sits in the last texture page column, off to the right of the
// 640x480 display. The glyphs are spread out from where psyqo puts its font, one
// next to the other, into cells with a transparent border all around. A scaled
// quad takes its texels up to half a texel away from where its corners say, so it
// has to start and end in that border for each texel to come out the same size.
static constexpr psyqo::Vertex c_fontLocation = {{.x = 960, .y = 256}};
static constexpr psyqo::Vertex c_atlasLocation = {{.x = 960, .y = 416}};
static constexpr psyqo::Vertex c_paletteLocation = {{.x = 960, .y = 510}};
static constexpr int CELL_WIDTH = 12;
static constexpr int CELL_HEIGHT = Text::GLYPH_HEIGHT + 2;
static constexpr int CELLS_PER_ROW = 21;
static constexpr int GLYPHS = 95;

struct VRAMCopy {
    uint32_t command = 0x80000000;
    psyqo::Vertex from, to, size;
};

// Where the glyph itself starts inside of the texture page.
static constexpr int glyphU(int c) { return 4 + (c % CELLS_PER_ROW) * CELL_WIDTH; }
static constexpr int glyphV(int c) { return (c_atlasLocation.y & 0xff) + 1 + (c / CELLS_PER_ROW) * CELL_HEIGHT; }

void Text::init(psyqo::GPU &gpu) {
    m_gpu = &gpu;
    m_font.uploadSystemFont(gpu, c_fontLocation);
    psyqo::Prim::FastFill fill;
    fill.rect = {.pos = c_atlasLocation, .size = {{.w = 64, .h = 96}}};
    gpu.sendPrimitive(fill);
    for (int c = 0; c < GLYPHS; c++) {
        VRAMCopy copy;
        copy.from = {
            {.x = int16_t(c_fontLocation.x + (c & 31) * 2), .y = int16_t(c_fontLocation.y + (c >> 5) * GLYPH_HEIGHT)}};
        copy.to = {{.x = int16_t(c_atlasLocation.x + glyphU(c) / 4), .y = int16_t(256 + glyphV(c))}};
        copy.size = {{.w = GLYPH_WIDTH / 4, .h = GLYPH_HEIGHT}};
        gpu.sendPrimitive(copy);
    }
    // Transparent, then white for the quads to tint.
    psyqo::Prim::VRAMUpload upload;
    upload.region = {.pos = c_paletteLocation, .size = {{.w = 2, .h = 1}}};
    gpu.sendPrimitive(upload);
    psyqo::Hardware::GPU::Data = 0x7fff0000;

    psyqo::PrimPieces::TPageAttr tpage;
    tpage.setPageX(c_atlasLocation.x >> 6)
        .setPageY(c_atlasLocation.y >> 8)
        .set(psyqo::Prim::TPageAttr::Tex4Bits)
        .setDithering(false)
        .enableDisplayArea();
    for (auto &parity : m_fragments) {
        for (auto &fragment : parity) {
            for (auto &quad : fragment.primitives) {
                quad.clutIndex = psyqo::PrimPieces::ClutIndex(c_paletteLocation);
                quad.tpage = tpage;
            }
        }
    }
}

void Text::begin(psyqo::GPU &gpu) {
    m_parity = gpu.getParity();
    m_used = 0;
}

Text::Fragment *Text::next() {
    if (m_used == FRAGMENTS) return nullptr;
    auto fragment = &m_fragments[m_parity][m_used++];
    fragment->count = 0;
    return fragment;
}

void Text::print(const char *text, int x, int y, int scale, psyqo::Color color) {
    // A textured color of 128 is full brightness.
    color.r >>= 1;
    color.g >>= 1;
    color.b >>= 1;
    Fragment *fragment = nullptr;
    for (; *text; text++, x += GLYPH_WIDTH * scale) {
        uint8_t c = *text;
        if (c == ' ') continue;
        if ((c < 32) || (c > 126)) c = '?';
        c -= 32;
        if (fragment && (fragment->count == QUADS)) {
            m_gpu->chain(*fragment);
            fragment = nullptr;
        }
        if (!fragment) fragment = next();
        if (!fragment) return;
        auto &quad = fragment->primitives[fragment->count++];
        // One texel of border on each side.
        const uint8_t u = glyphU(c) - 1;
        const uint8_t v = glyphV(c) - 1;
        const uint8_t uFar = u + GLYPH_WIDTH + 2;
        const uint8_t vFar = v + GLYPH_HEIGHT + 2;
        const int16_t left = x - scale;
        const int16_t top = y - scale;
        const int16_t right = left + (GLYPH_WIDTH + 2) * scale;
        const int16_t bottom = top + (GLYPH_HEIGHT + 2) * scale;
        quad.setColor(color);
        quad.pointA = {{.x = left, .y = top}};
        quad.pointB = {{.x = right, .y = top}};
        quad.pointC = {{.x = left, .y = bottom}};
        quad.pointD = {{.x = right, .y = bottom}};
        quad.uvA = {.u = u, .v = v};
        quad.uvB = {.u = uFar, .v = v};
        quad.uvC.u = u;
        quad.uvC.v = vFar;
        quad.uvD.u = uFar;
        quad.uvD.v = vFar;
    }
    if (fragment) m_gpu->chain(*fragment);
}

void Text::printCentred(const char *text, int y, int scale, psyqo::Color color) {
    int length = 0;
    while (text[length]) length++;
    print(text, (640 - length * GLYPH_WIDTH * scale) / 2, y, scale, color);
}

}  // namespace shello
