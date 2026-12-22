/*

MIT License

Copyright (c) 2023 PCSX-Redux authors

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

namespace {

struct Weights {
    psyqo::FixedPoint<> f1, f2, f3, f4;
};

Weights weights(psyqo::FixedPoint<> t) {
    using namespace psyqo::fixed_point_literals;
    psyqo::FixedPoint<> t2 = t * t;
    psyqo::FixedPoint<> t3 = t2 * t;

    psyqo::FixedPoint<> mt = 1.0_fp - t;
    psyqo::FixedPoint<> mt2 = mt * mt;

    // The four Bernstein weights sum to one. Deriving the first from the other
    // three makes the sum exact in fixed point, so a point on the curve does not
    // drift toward the origin as t moves; summing four truncated weights did.
    psyqo::FixedPoint<> f2 = mt2 * t * 3;
    psyqo::FixedPoint<> f3 = mt * t2 * 3;
    psyqo::FixedPoint<> f4 = t3;
    psyqo::FixedPoint<> f1 = 1.0_fp - f2 - f3 - f4;

    return {f1, f2, f3, f4};
}

}  // namespace

psyqo::Vec2 psyqo::Bezier::cubic(const psyqo::Vec2& a, const psyqo::Vec2& b, const psyqo::Vec2& c, const psyqo::Vec2& d,
                                 psyqo::FixedPoint<> t) {
    auto [f1, f2, f3, f4] = weights(t);

    FixedPoint<> x = a.x * f1 + b.x * f2 + c.x * f3 + d.x * f4;
    FixedPoint<> y = a.y * f1 + b.y * f2 + c.y * f3 + d.y * f4;

    return {x, y};
}

psyqo::Vec3 psyqo::Bezier::cubic(const psyqo::Vec3& a, const psyqo::Vec3& b, const psyqo::Vec3& c, const psyqo::Vec3& d,
                                 psyqo::FixedPoint<> t) {
    auto [f1, f2, f3, f4] = weights(t);

    FixedPoint<> x = a.x * f1 + b.x * f2 + c.x * f3 + d.x * f4;
    FixedPoint<> y = a.y * f1 + b.y * f2 + c.y * f3 + d.y * f4;
    FixedPoint<> z = a.z * f1 + b.z * f2 + c.z * f3 + d.z * f4;

    return {x, y, z};
}
