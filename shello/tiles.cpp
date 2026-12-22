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

#include "shello/tiles.hh"

#include "psyqo/primitives/misc.hh"

namespace shello {

// Off to the right of the display, next to where Text keeps its font.
static constexpr psyqo::Vertex c_tilesLocation = {{.x = 896, .y = 0}};
static constexpr psyqo::Vertex c_palettesLocation = {{.x = 896, .y = 256}};

void Tiles::init(psyqo::GPU &gpu) {
    // The last line of a quad can take texels from the first line of the cell
    // below, even if nothing was put there.
    psyqo::Prim::FastFill fill;
    fill.rect = {.pos = c_tilesLocation, .size = {{.w = 64, .h = 256}}};
    gpu.sendPrimitive(fill);
    m_tpage.setPageX(c_tilesLocation.x >> 6)
        .setPageY(c_tilesLocation.y >> 8)
        .set(psyqo::Prim::TPageAttr::Tex4Bits)
        .setDithering(false)
        .enableDisplayArea();
}

void Tiles::begin(psyqo::GPU &gpu) {
    m_gpu = &gpu;
    m_parity = gpu.getParity();
    m_draws = 0;

    int uploads = 0;
    for (int i = 0; (i < PALETTES) && (uploads < UPLOADS); i++) {
        if (!m_paletteChanged[i]) continue;
        m_paletteChanged[i] = false;
        auto &fragment = m_paletteUploads[m_parity][uploads++];
        fragment.primitive.upload.region = {.pos = c_palettesLocation, .size = {{.w = 16, .h = 1}}};
        fragment.primitive.upload.region.pos.y += i;
        fragment.primitive.palette = m_palettes[i];
        gpu.chain(fragment);
    }

    uploads = 0;
    for (int i = 0; (i < COUNT) && (uploads < UPLOADS); i++) {
        if (!m_changed[i]) continue;
        m_changed[i] = false;
        auto &fragment = m_uploads[m_parity][uploads++];
        auto &region = fragment.primitive.upload.region;
        region = {.pos = c_tilesLocation, .size = {{.w = CELL_WIDTH / 4, .h = CELL_HEIGHT}}};
        region.pos.x += (i % CELLS_PER_ROW) * (CELL_WIDTH / 4);
        region.pos.y += (i / CELLS_PER_ROW) * CELL_HEIGHT;
        // The first and last lines, and 4 pixels on each side, stay transparent.
        uint32_t *to = fragment.primitive.words;
        *to++ = 0;
        *to++ = 0;
        *to++ = 0;
        const uint32_t *from = m_pixels[i].words;
        for (int y = 0; y < SIZE; y++, from += 2) {
            *to++ = from[0] << 16;
            *to++ = (from[0] >> 16) | (from[1] << 16);
            *to++ = from[1] >> 16;
        }
        *to++ = 0;
        *to++ = 0;
        *to++ = 0;
        gpu.chain(fragment);
    }
}

void Tiles::draw(int tile, int palette, int x, int y, int scale, psyqo::Color color) {
    // What is not in VRAM yet can wait for a frame or two.
    if ((m_draws == DRAWS) || m_changed[tile] || m_paletteChanged[palette]) return;
    auto &fragment = m_quads[m_parity][m_draws++];
    auto &quad = fragment.primitive;
    // One texel of border on each side.
    const uint8_t u = (tile % CELLS_PER_ROW) * CELL_WIDTH + 3;
    const uint8_t v = (tile / CELLS_PER_ROW) * CELL_HEIGHT;
    const uint8_t uFar = u + SIZE + 2;
    const uint8_t vFar = v + SIZE + 2;
    const int16_t left = x - scale;
    const int16_t top = y - scale;
    const int16_t right = left + (SIZE + 2) * scale;
    const int16_t bottom = top + (SIZE + 2) * scale;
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
    psyqo::Vertex clut = c_palettesLocation;
    clut.y += palette;
    quad.clutIndex = psyqo::PrimPieces::ClutIndex(clut);
    quad.tpage = m_tpage;
    m_gpu->chain(fragment);
}

}  // namespace shello
