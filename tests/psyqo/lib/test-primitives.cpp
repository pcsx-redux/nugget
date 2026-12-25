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

#include "psyqo/primitives/common.hh"
#include "psyqo/primitives/control.hh"
#include "psyqo/primitives/lines.hh"
#include "psyqo/primitives/misc.hh"
#include "psyqo/primitives/quads.hh"
#include "psyqo/primitives/rectangles.hh"
#include "psyqo/primitives/sprites.hh"
#include "psyqo/primitives/triangles.hh"
#include "snitch_all.hpp"

using namespace psyqo;

namespace {

// The word the GPU receives first.
template <typename P>
uint32_t firstWord(const P& primitive) {
    uint32_t word;
    __builtin_memcpy(&word, &primitive, sizeof(word));
    return word;
}

}  // namespace

// --- Vertex ---

TEST_CASE("Vertex size is 32 bits") { REQUIRE(sizeof(Vertex) == 4); }

TEST_CASE("Vertex field aliases share memory") {
    Vertex v;
    v.x = 42;
    REQUIRE(v.u == 42);
    REQUIRE(v.s == 42);
    REQUIRE(v.w == 42);
    v.y = 99;
    REQUIRE(v.v == 99);
    REQUIRE(v.t == 99);
    REQUIRE(v.h == 99);
}

TEST_CASE("Vertex packed representation") {
    Vertex v;
    v.x = 0x1234;
    v.y = 0x5678;
    // Little-endian MIPS: x in low 16 bits, y in high 16 bits
    REQUIRE(v.packed == 0x56781234u);
}

// --- Rect ---

TEST_CASE("Rect size is 64 bits") { REQUIRE(sizeof(Rect) == 8); }

TEST_CASE("Rect isEmpty") {
    Rect r;
    r.pos.x = 10;
    r.pos.y = 20;
    r.size.w = 0;
    r.size.h = 0;
    REQUIRE(r.isEmpty());

    r.size.w = 100;
    REQUIRE_FALSE(r.isEmpty());
}

TEST_CASE("Rect alias accessors") {
    Rect r;
    r.a.x = 10;
    REQUIRE(r.pos.x == 10);
    r.b.y = 20;
    REQUIRE(r.size.h == 20);
}

// --- Color ---

TEST_CASE("Color size is 32 bits") { REQUIRE(sizeof(Color) == 4); }

TEST_CASE("Color channel ordering") {
    Color c;
    c.r = 0x11;
    c.g = 0x22;
    c.b = 0x33;
    c.user = 0x00;
    // Little-endian: r is lowest byte
    REQUIRE(c.packed == 0x00332211u);
}

TEST_CASE("Color packed to channels") {
    Color c;
    c.packed = 0x00ff8040u;
    REQUIRE(c.r == 0x40);
    REQUIRE(c.g == 0x80);
    REQUIRE(c.b == 0xff);
    REQUIRE(c.user == 0x00);
}

// --- Drawing area and offset ---

TEST_CASE("DrawingOffset takes negative coordinates", "[primitives]") {
    REQUIRE(firstWord(Prim::DrawingOffset(Vertex{{.x = 160, .y = 120}})) == 0xe503c0a0u);
    REQUIRE(firstWord(Prim::DrawingOffset(Vertex{{.x = -1, .y = 0}})) == 0xe50007ffu);
    REQUIRE(firstWord(Prim::DrawingOffset(Vertex{{.x = 0, .y = -16}})) == 0xe53f8000u);
    REQUIRE(firstWord(Prim::DrawingOffset(Vertex{{.x = -1024, .y = -1024}})) == 0xe5200400u);
}

TEST_CASE("Drawing area corners keep their command byte", "[primitives]") {
    REQUIRE(firstWord(Prim::DrawingAreaStart(Vertex{{.x = 0, .y = 256}})) == 0xe3040000u);
    REQUIRE(firstWord(Prim::DrawingAreaEnd(Vertex{{.x = 1024, .y = 512}})) == 0xe407ffffu);
    REQUIRE((firstWord(Prim::DrawingAreaStart(Vertex{{.x = -8, .y = 0}})) >> 24) == 0xe3u);
    REQUIRE((firstWord(Prim::DrawingAreaEnd(Vertex{{.x = 0, .y = 0}})) >> 24) == 0xe4u);
}

// --- Color::user ---

TEST_CASE("Color::user stays out of the command byte", "[color-user]") {
    constexpr Color c = {.packed = 0xff102030};
    CHECK(firstWord(Prim::Line(c)) == 0x40102030u);
    CHECK(firstWord(Prim::GouraudLine(c)) == 0x50102030u);
    CHECK(firstWord(Prim::PolyLineBegin(c)) == 0x48102030u);
    CHECK(firstWord(Prim::PolyLine<2>(c)) == 0x48102030u);
    CHECK(firstWord(Prim::Rectangle(c)) == 0x60102030u);
    CHECK(firstWord(Prim::Pixel(c)) == 0x68102030u);
    CHECK(firstWord(Prim::Rectangle8x8(c)) == 0x70102030u);
    CHECK(firstWord(Prim::Rectangle16x16(c)) == 0x78102030u);
    CHECK(firstWord(Prim::Sprite(c)) == 0x64102030u);
    CHECK(firstWord(Prim::Sprite1x1(c)) == 0x6c102030u);
    CHECK(firstWord(Prim::Sprite8x8(c)) == 0x74102030u);
    CHECK(firstWord(Prim::Sprite16x16(c)) == 0x7c102030u);
    CHECK(firstWord(Prim::FastFill(c)) == 0x02102030u);
    Prim::FastFill fill;
    fill.setColor(c);
    CHECK(firstWord(fill) == 0x02102030u);
}

// --- Copies in another color ---

template <typename P>
void checkRecolored(const char* name, uint32_t flags = 0x02000000) {
    INFO(name);
    P original;
    uint32_t words[sizeof(P) / 4];
    for (unsigned i = 0; i < sizeof(P) / 4; i++) words[i] = 0x01010101 * (i + 0x10);
    // The command stays what it is, semi transparent, and without a blend of the texture.
    words[0] = (firstWord(original) & 0xff000000) | flags | 0x123456;
    __builtin_memcpy(&original, words, sizeof(P));
    const P copy(original, Color{.packed = 0xff818283});
    uint32_t copied[sizeof(P) / 4];
    __builtin_memcpy(copied, &copy, sizeof(P));
    REQUIRE(copied[0] == ((words[0] & 0xff000000) | 0x818283));
    for (unsigned i = 1; i < sizeof(P) / 4; i++) REQUIRE(copied[i] == words[i]);
}

TEST_CASE("Triangles and quads copied in another color keep the rest") {
    checkRecolored<Prim::Triangle>("Triangle");
    checkRecolored<Prim::TexturedTriangle>("TexturedTriangle", 0x03000000);
    checkRecolored<Prim::GouraudTriangle>("GouraudTriangle");
    checkRecolored<Prim::GouraudTexturedTriangle>("GouraudTexturedTriangle", 0x03000000);
    checkRecolored<Prim::Quad>("Quad");
    checkRecolored<Prim::TexturedQuad>("TexturedQuad", 0x03000000);
    checkRecolored<Prim::GouraudQuad>("GouraudQuad");
    checkRecolored<Prim::GouraudTexturedQuad>("GouraudTexturedQuad", 0x03000000);
}
