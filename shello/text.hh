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

#include "psyqo/font.hh"
#include "psyqo/fragments.hh"
#include "psyqo/gpu.hh"
#include "psyqo/primitives/quads.hh"

namespace shello {

// Text in psyqo's 8x16 system font, enlarged so it can be read from a couch.
// Lines are chained to the current frame, on top of what was chained before.
class Text {
  public:
    static constexpr int GLYPH_WIDTH = 8;
    static constexpr int GLYPH_HEIGHT = 16;

    // Call once, from createScene().
    void init(psyqo::GPU &gpu);
    // Call once per frame, before the first print.
    void begin(psyqo::GPU &gpu);
    void print(const char *text, int x, int y, int scale, psyqo::Color color);
    // Centred on a 640 wide screen.
    void printCentred(const char *text, int y, int scale, psyqo::Color color);

  private:
    static constexpr unsigned QUADS = 24;
    static constexpr unsigned FRAGMENTS = 24;
    using Fragment = psyqo::Fragments::FixedFragment<psyqo::Prim::TexturedQuad, QUADS>;
    Fragment *next();

    psyqo::GPU *m_gpu = nullptr;
    psyqo::Font<1> m_font;
    unsigned m_parity = 0;
    unsigned m_used = 0;
    Fragment m_fragments[2][FRAGMENTS];
};

}  // namespace shello
