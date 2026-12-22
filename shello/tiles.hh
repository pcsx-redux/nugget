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

#pragma once

#include <stdint.h>

#include "psyqo/fragments.hh"
#include "psyqo/gpu.hh"
#include "psyqo/primitives/control.hh"
#include "psyqo/primitives/quads.hh"

namespace shello {

// Small 16x16 pictures of 16 colors, drawn enlarged: save icons, and the glyphs
// of the BIOS's Japanese font. They live in memory, and go to VRAM a few at a
// time, as a part of the frame that follows a change.
class Tiles {
  public:
    static constexpr int COUNT = 140;
    static constexpr int PALETTES = 32;
    static constexpr int SIZE = 16;

    // 4 bits per pixel, leftmost pixel in the lowest bits, two words per line.
    struct Pixels {
        uint32_t words[SIZE * 2];
    };
    struct Palette {
        alignas(4) uint16_t colors[16];
    };

    // Call once, from createScene().
    void init(psyqo::GPU &gpu);
    // Each marks the tile, or the palette, as changed.
    Pixels &change(int tile) {
        m_changed[tile] = true;
        return m_pixels[tile];
    }
    Palette &changePalette(int palette) {
        m_paletteChanged[palette] = true;
        return m_palettes[palette];
    }
    // Call once per frame, before the first draw.
    void begin(psyqo::GPU &gpu);
    // A color of 128 is full brightness.
    void draw(int tile, int palette, int x, int y, int scale, psyqo::Color color);

  private:
    // A tile sits in a cell with a transparent border, for the same reason as the
    // glyphs in Text.
    static constexpr int CELL_WIDTH = 24;
    static constexpr int CELL_HEIGHT = SIZE + 2;
    static constexpr int CELLS_PER_ROW = 10;
    static constexpr int UPLOADS = 8;
    static constexpr int DRAWS = 80;

    struct PixelUpload {
        uint32_t flushCache = 0x01000000;
        psyqo::Prim::VRAMUpload upload;
        uint32_t words[CELL_WIDTH / 8 * CELL_HEIGHT];
    };
    struct PaletteUpload {
        psyqo::Prim::VRAMUpload upload;
        Palette palette;
    };

    psyqo::GPU *m_gpu = nullptr;
    unsigned m_parity = 0;
    int m_draws = 0;
    psyqo::PrimPieces::TPageAttr m_tpage;
    bool m_changed[COUNT] = {};
    bool m_paletteChanged[PALETTES] = {};
    Pixels m_pixels[COUNT];
    Palette m_palettes[PALETTES];
    psyqo::Fragments::SimpleFragment<PixelUpload> m_uploads[2][UPLOADS];
    psyqo::Fragments::SimpleFragment<PaletteUpload> m_paletteUploads[2][UPLOADS];
    psyqo::Fragments::SimpleFragment<psyqo::Prim::TexturedQuad> m_quads[2][DRAWS];
};

}  // namespace shello
