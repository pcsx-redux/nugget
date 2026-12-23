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

#include "psyqo/application.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "snitch_all.hpp"

using namespace psyqo;

namespace {

Application s_app;

// Exposes the one fragment the printing methods fill. Only the chain methods
// are used, and the chain is never sent.
class TestFont : public FontBase {
  public:
    unsigned count() const { return m_fragment.count; }
    PrimPieces::TexInfo texInfo(unsigned i) const { return m_fragment.primitives[i].texInfo; }
    uint16_t clut0() const { return m_fragment.prologue.pixel & 0xffff; }
    uint16_t clut1() const { return m_fragment.prologue.pixel >> 16; }

  private:
    GlyphsFragment* getGlyphFragment(bool) override { return &m_fragment; }
    void forEach(eastl::function<void(GlyphsFragment&)>&& cb) override { cb(m_fragment); }
    GlyphsFragment m_fragment;
};

TestFont s_font;

constexpr Vertex c_origin = {{.x = 0, .y = 0}};

}  // namespace

TEST_CASE("Font glyphs start each row at the left of the page", "[font]") {
    s_font.initialize(s_app.gpu(), {{.x = 960, .y = 0}}, {{.w = 6, .h = 16}});
    // 256 / 6 is 42 glyphs per row, and glyph 0 is the space.
    s_font.chainprint(s_app.gpu(), "!IJK", c_origin, {{.r = 255, .g = 255, .b = 255}});
    REQUIRE(s_font.count() == 4u);
    REQUIRE(s_font.texInfo(0).u == 6);
    REQUIRE(s_font.texInfo(0).v == 0);
    REQUIRE(s_font.texInfo(1).u == 41 * 6);
    REQUIRE(s_font.texInfo(1).v == 0);
    REQUIRE(s_font.texInfo(2).u == 0);
    REQUIRE(s_font.texInfo(2).v == 16);
    REQUIRE(s_font.texInfo(3).u == 6);
    REQUIRE(s_font.texInfo(3).v == 16);
}

// A texel of 0000h is transparent, 8000h is black.
TEST_CASE("Font draws black text", "[font]") {
    s_font.initialize(s_app.gpu(), {{.x = 960, .y = 0}}, {{.w = 8, .h = 16}});
    constexpr Color black = {{.r = 0, .g = 0, .b = 0}};
    constexpr Color nearBlack = {{.r = 7, .g = 7, .b = 7}};
    s_font.chainprint(s_app.gpu(), "A", c_origin, black);
    REQUIRE(s_font.clut1() == 0x8000);
    s_font.chainprint(s_app.gpu(), eastl::string_view("A"), c_origin, nearBlack);
    REQUIRE(s_font.clut1() == 0x8000);
    s_font.chainprintf(s_app.gpu(), c_origin, black, "A");
    REQUIRE(s_font.clut1() == 0x8000);
    REQUIRE(s_font.clut0() == 0);
}

TEST_CASE("Font colors other than black keep bit 15 clear", "[font]") {
    s_font.initialize(s_app.gpu(), {{.x = 960, .y = 0}}, {{.w = 8, .h = 16}});
    s_font.chainprint(s_app.gpu(), "A", c_origin, {{.r = 255, .g = 255, .b = 255}});
    REQUIRE(s_font.clut1() == 0x7fff);
    s_font.chainprint(s_app.gpu(), "A", c_origin, {{.r = 8, .g = 0, .b = 0}});
    REQUIRE(s_font.clut1() == 0x0001);
}
