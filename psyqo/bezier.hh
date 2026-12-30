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

#pragma once

#include "psyqo/vector.hh"

namespace psyqo {

/**
 * @brief Cubic Bezier curves, computed in software.
 */
namespace Bezier {

/**
 * @brief The weights of the four points of a cubic Bezier curve.
 */
struct Weights {
    FixedPoint<> a, b, c, d;
};

/**
 * @brief Computes the weights of the four points of a cubic Bezier curve.
 *
 * @details The weights add up to exactly one, so a curve far from the origin does
 * not drift toward it. Three are rounded to nearest, and the one of the end point
 * that `t` is closest to is what remains.
 *
 * @param t The point on the curve to sample, from 0.0 to 1.0. It is not checked.
 * @return Weights The weights of the start, the two control points, and the end.
 */
constexpr Weights weights(FixedPoint<> t) {
    constexpr int32_t one = FixedPoint<>::scale;
    int32_t u = t.raw();
    int32_t v = one - u;
    // 36 fractional bits down to 12.
    auto round = [](int64_t w) { return int32_t((w + (1 << 23)) >> 24); };
    int32_t b = round(int64_t(v * v) * (3 * u));
    int32_t c = round(int64_t(u * u) * (3 * v));
    int32_t a, d;
    if (u < v) {
        d = round(int64_t(u * u) * u);
        a = one - b - c - d;
    } else {
        a = round(int64_t(v * v) * v);
        d = one - a - b - c;
    }
    return {FixedPoint<>(a, FixedPoint<>::RAW), FixedPoint<>(b, FixedPoint<>::RAW), FixedPoint<>(c, FixedPoint<>::RAW),
            FixedPoint<>(d, FixedPoint<>::RAW)};
}

/**
 * @brief Cubic Bezier curve helper function.
 *
 * @param a Start of the Bezier curve.
 * @param b Control point 1.
 * @param c Control point 2.
 * @param d End of the Bezier curve.
 * @param t The point on the curve to sample, from 0.0 to 1.0. It is not checked.
 * @return Vec2 The point on the curve at t.
 */
Vec2 cubic(const Vec2& a, const Vec2& b, const Vec2& c, const Vec2& d, FixedPoint<> t);

/**
 * @brief Cubic Bezier curve helper function, for 3D points.
 *
 * @param a Start of the Bezier curve.
 * @param b Control point 1.
 * @param c Control point 2.
 * @param d End of the Bezier curve.
 * @param t The point on the curve to sample, from 0.0 to 1.0. It is not
 * checked.
 * @return Vec3 The point on the curve at t.
 */
Vec3 cubic(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, FixedPoint<> t);

}  // namespace Bezier

}  // namespace psyqo
