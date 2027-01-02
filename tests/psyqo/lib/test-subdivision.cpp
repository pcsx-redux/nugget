/*

MIT License

Copyright (c) 2027 PCSX-Redux authors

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

#include "psyqo/subdivision.hh"
#include "snitch_all.hpp"

using namespace psyqo;
using Subdivision::TexturedVertex;

namespace {

struct Point {
    int32_t x, z;
    bool operator==(const Point&) const = default;
};
struct Quad {
    Point p[4];
};
struct Fill {
    Point v0, mid, v1;
};

// A square of SIZE by SIZE, divided up to three times.
constexpr unsigned DEPTH = 3;
constexpr int32_t SIZE = 4096;

Quad s_quads[64];
Fill s_fills[256];
unsigned s_quadCount;
unsigned s_fillCount;

Point pointOf(const TexturedVertex& v) { return {v.position.x.raw(), v.position.z.raw()}; }

template <typename Decide>
void divide(unsigned edges, Decide&& decide) {
    s_quadCount = s_fillCount = 0;
    auto vertex = [](int32_t x, int32_t z) {
        TexturedVertex v = {};
        v.position.x = FixedPoint<>(x, FixedPoint<>::RAW);
        v.position.z = FixedPoint<>(z, FixedPoint<>::RAW);
        return v;
    };
    using V = const TexturedVertex&;
    Subdivision::divideQuad(
        vertex(0, 0), vertex(SIZE, 0), vertex(0, SIZE), vertex(SIZE, SIZE), DEPTH, edges, decide,
        [](V a, V b, V c, V d) {
            if (s_quadCount < 64) s_quads[s_quadCount] = {{pointOf(a), pointOf(b), pointOf(c), pointOf(d)}};
            s_quadCount++;
        },
        [](V v0, V mid, V v1) {
            if (s_fillCount < 256) s_fills[s_fillCount] = {pointOf(v0), pointOf(mid), pointOf(v1)};
            s_fillCount++;
        });
}

// Strictly between the two ends, all three on a line along one axis.
bool isInside(Point p, Point a, Point b) {
    auto between = [](int32_t v, int32_t from, int32_t to) {
        return from < to ? from < v && v < to : to < v && v < from;
    };
    return (p.x == a.x && p.x == b.x && between(p.z, a.z, b.z)) || (p.z == a.z && p.z == b.z && between(p.x, a.x, b.x));
}

bool isFilled(Point p, Point a, Point b) {
    for (unsigned i = 0; i < s_fillCount; i++) {
        const auto& f = s_fills[i];
        if (f.mid == p && isInside(p, f.v0, f.v1) && isInside(p, a, b)) return true;
    }
    return false;
}

// How many corners of a quad are in the middle of another one's edge, without a triangle there.
unsigned cracks() {
    static constexpr unsigned edges[4][2] = {{0, 1}, {1, 3}, {2, 3}, {0, 2}};
    unsigned ret = 0;
    for (unsigned i = 0; i < s_quadCount; i++) {
        for (const auto& edge : edges) {
            const Point a = s_quads[i].p[edge[0]], b = s_quads[i].p[edge[1]];
            for (unsigned j = 0; j < s_quadCount; j++) {
                for (const auto& p : s_quads[j].p) {
                    if (isInside(p, a, b) && !isFilled(p, a, b)) ret++;
                }
            }
        }
    }
    return ret;
}

}  // namespace

TEST_CASE("Subdivision: a quad divided only towards one corner has no open cracks") {
    divide(Subdivision::AllEdges, [](const TexturedVertex& a, const TexturedVertex&, const TexturedVertex&,
                                     const TexturedVertex&, unsigned) { return pointOf(a) == Point{0, 0}; });
    REQUIRE(s_quadCount == 10u);
    REQUIRE(cracks() == 0u);
}

TEST_CASE("Subdivision: a quad divided around a point inside has no open cracks") {
    divide(Subdivision::AllEdges, [](const TexturedVertex& a, const TexturedVertex&, const TexturedVertex&,
                                     const TexturedVertex& d, unsigned) {
        const Point from = pointOf(a), to = pointOf(d);
        constexpr Point at = {SIZE / 2, SIZE * 3 / 8};
        return from.x <= at.x && at.x <= to.x && from.z <= at.z && at.z <= to.z;
    });
    REQUIRE(s_quadCount == 16u);
    REQUIRE(cracks() == 0u);
}

TEST_CASE("Subdivision: triangles come only where they are asked for") {
    auto always = [](const TexturedVertex&, const TexturedVertex&, const TexturedVertex&, const TexturedVertex&,
                     unsigned) { return true; };
    divide(Subdivision::NoEdges, always);
    REQUIRE(s_quadCount == 64u);
    REQUIRE(s_fillCount == 0u);
    REQUIRE(cracks() == 0u);
    // 1, 2 and 4 along each side
    divide(Subdivision::OuterEdges, always);
    REQUIRE(s_fillCount == 28u);
    divide(Subdivision::EdgeAB, always);
    REQUIRE(s_fillCount == 7u);
}
