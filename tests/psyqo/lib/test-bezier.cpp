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

#include "psyqo/bezier.hh"
#include "snitch_all.hpp"

using namespace psyqo;
using namespace psyqo::fixed_point_literals;

// --- Endpoint interpolation ---

TEST_CASE("Bezier cubic at t=0 returns start point") {
    Vec2 a, b, c, d;
    a.x = 0.0;
    a.y = 0.0;
    b.x = 1.0;
    b.y = 2.0;
    c.x = 3.0;
    c.y = 4.0;
    d.x = 5.0;
    d.y = 6.0;
    auto p = Bezier::cubic(a, b, c, d, 0.0_fp);
    REQUIRE(p.x.raw() == a.x.raw());
    REQUIRE(p.y.raw() == a.y.raw());
}

TEST_CASE("Bezier cubic at t=1 returns end point") {
    Vec2 a, b, c, d;
    a.x = 0.0;
    a.y = 0.0;
    b.x = 1.0;
    b.y = 2.0;
    c.x = 3.0;
    c.y = 4.0;
    d.x = 5.0;
    d.y = 6.0;
    auto p = Bezier::cubic(a, b, c, d, 1.0_fp);
    auto dx = p.x.raw() - d.x.raw();
    auto dy = p.y.raw() - d.y.raw();
    REQUIRE(dx >= -5);
    REQUIRE(dx <= 5);
    REQUIRE(dy >= -5);
    REQUIRE(dy <= 5);
}

// --- Linear case ---

TEST_CASE("Bezier cubic with collinear control points is linear") {
    Vec2 a, b, c, d;
    a.x = 0.0;
    a.y = 0.0;
    b.x = 1.0;
    b.y = 1.0;
    c.x = 2.0;
    c.y = 2.0;
    d.x = 3.0;
    d.y = 3.0;
    auto mid = Bezier::cubic(a, b, c, d, 0.5_fp);
    auto diff_x = mid.x.raw() - FixedPoint<>(1.5).raw();
    auto diff_y = mid.y.raw() - FixedPoint<>(1.5).raw();
    REQUIRE(diff_x >= -5);
    REQUIRE(diff_x <= 5);
    REQUIRE(diff_y >= -5);
    REQUIRE(diff_y <= 5);
}

// --- 3D variant ---

TEST_CASE("Bezier 3D cubic at t=0 returns start") {
    Vec3 a, b, c, d;
    a.x = 1.0;
    a.y = 2.0;
    a.z = 3.0;
    b.x = 4.0;
    b.y = 5.0;
    b.z = 6.0;
    c.x = 7.0;
    c.y = 8.0;
    c.z = 9.0;
    d.x = 10.0;
    d.y = 11.0;
    d.z = 12.0;
    auto p = Bezier::cubic(a, b, c, d, 0.0_fp);
    REQUIRE(p.x.raw() == a.x.raw());
    REQUIRE(p.y.raw() == a.y.raw());
    REQUIRE(p.z.raw() == a.z.raw());
}

TEST_CASE("Bezier 3D cubic at t=1 returns end") {
    Vec3 a, b, c, d;
    a.x = 1.0;
    a.y = 2.0;
    a.z = 3.0;
    b.x = 4.0;
    b.y = 5.0;
    b.z = 6.0;
    c.x = 7.0;
    c.y = 8.0;
    c.z = 9.0;
    d.x = 10.0;
    d.y = 11.0;
    d.z = 12.0;
    auto p = Bezier::cubic(a, b, c, d, 1.0_fp);
    auto dx = p.x.raw() - d.x.raw();
    auto dy = p.y.raw() - d.y.raw();
    auto dz = p.z.raw() - d.z.raw();
    REQUIRE(dx >= -5);
    REQUIRE(dx <= 5);
    REQUIRE(dy >= -5);
    REQUIRE(dy <= 5);
    REQUIRE(dz >= -5);
    REQUIRE(dz <= 5);
}

// --- Midpoint with symmetric curve ---

TEST_CASE("Bezier symmetric curve midpoint") {
    // Symmetric curve: a=(0,0), b=(0,1), c=(1,1), d=(1,0)
    // At t=0.5, the midpoint should be approximately (0.5, 0.75)
    Vec2 a, b, c, d;
    a.x = 0.0;
    a.y = 0.0;
    b.x = 0.0;
    b.y = 1.0;
    c.x = 1.0;
    c.y = 1.0;
    d.x = 1.0;
    d.y = 0.0;
    auto mid = Bezier::cubic(a, b, c, d, 0.5_fp);
    auto dx = mid.x.raw() - FixedPoint<>(0.5).raw();
    auto dy = mid.y.raw() - FixedPoint<>(0.75).raw();
    REQUIRE(dx >= -10);
    REQUIRE(dx <= 10);
    REQUIRE(dy >= -10);
    REQUIRE(dy <= 10);
}

// With four equal control points the curve is that point for every t. The
// Bernstein weights must sum to exactly one, or the sampled point drifts toward
// the origin by an amount that grows with distance.
TEST_CASE("Bezier cubic of four equal points is that point") {
    Vec2 p{FixedPoint<>(1000.0), FixedPoint<>(-320.0)};
    for (int32_t ti : {79, 512, 1000, 2048, 3000, 4000}) {
        FixedPoint<> t(ti, FixedPoint<>::RAW);
        auto q = Bezier::cubic(p, p, p, p, t);
        auto dx = q.x.raw() - p.x.raw();
        auto dy = q.y.raw() - p.y.raw();
        REQUIRE(dx >= -16);
        REQUIRE(dx <= 16);
        REQUIRE(dy >= -16);
        REQUIRE(dy <= 16);
    }
}

TEST_CASE("Bezier weights are the nearest values that add up to one") {
    int32_t worst = 0;
    bool sums = true;
    auto far = [](int32_t raw, uint64_t exact) {
        int64_t distance = (int64_t(raw) << 24) - int64_t(exact);
        return int32_t((distance < 0 ? -distance : distance) >> 23);
    };
    for (uint32_t u = 0; u <= 4096; u++) {
        uint64_t v = 4096 - u;
        auto w = Bezier::weights(FixedPoint<>(int32_t(u), FixedPoint<>::RAW));
        sums = sums && ((w.a + w.b + w.c + w.d).raw() == 4096);
        for (int32_t f : {far(w.a.raw(), v * v * v), far(w.b.raw(), 3 * v * v * u), far(w.c.raw(), 3 * v * u * u),
                          far(w.d.raw(), uint64_t(u) * u * u)}) {
            if (f > worst) worst = f;
        }
    }
    REQUIRE(sums);
    // In halves of the last bit.
    REQUIRE(worst <= 3);
}

TEST_CASE("Bezier cubic does not jump next to its end") {
    Vec2 a{FixedPoint<>(1000.0), FixedPoint<>(0.0)};
    Vec2 zero{FixedPoint<>(0.0), FixedPoint<>(0.0)};
    REQUIRE(Bezier::cubic(a, zero, zero, zero, FixedPoint<>(4095, FixedPoint<>::RAW)).x.raw() == 0);
    REQUIRE(Bezier::cubic(zero, zero, zero, a, FixedPoint<>(1, FixedPoint<>::RAW)).x.raw() == 0);
}
