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

#include "psyqo/soft-math.hh"

#include "common/math/math.h"

using namespace psyqo::fixed_point_literals;
using namespace psyqo::trig_literals;

void psyqo::SoftMath::generateRotationMatrix33(Matrix33 *m, Angle t, Axis a, const Trig<> &trig) {
    auto s = trig.sin(t);
    auto c = trig.cos(t);
    switch (a) {
        case Axis::X:
            m->vs[0].x = 1.0_fp;
            m->vs[0].y = 0.0_fp;
            m->vs[0].z = 0.0_fp;
            m->vs[1].x = 0.0_fp;
            m->vs[1].y = c;
            m->vs[1].z = s;
            m->vs[2].x = 0.0_fp;
            m->vs[2].y = -s;
            m->vs[2].z = c;
            break;
        case Axis::Y:
            m->vs[0].x = c;
            m->vs[0].y = 0.0_fp;
            m->vs[0].z = -s;
            m->vs[1].x = 0.0_fp;
            m->vs[1].y = 1.0_fp;
            m->vs[1].z = 0.0_fp;
            m->vs[2].x = s;
            m->vs[2].y = 0.0_fp;
            m->vs[2].z = c;
            break;
        case Axis::Z:
            m->vs[0].x = c;
            m->vs[0].y = s;
            m->vs[0].z = 0.0_fp;
            m->vs[1].x = -s;
            m->vs[1].y = c;
            m->vs[1].z = 0.0_fp;
            m->vs[2].x = 0.0_fp;
            m->vs[2].y = 0.0_fp;
            m->vs[2].z = 1.0_fp;
            break;
    }
}

psyqo::Matrix33 psyqo::SoftMath::generateRotationMatrix33(Angle t, Axis a, const Trig<> &trig) {
    auto s = trig.sin(t);
    auto c = trig.cos(t);
    switch (a) {
        case Axis::X: {
            return Matrix33{{{
                                 .x = 1.0_fp,
                                 .y = 0.0_fp,
                                 .z = 0.0_fp,
                             },
                             {
                                 .x = 0.0_fp,
                                 .y = c,
                                 .z = s,
                             },
                             {
                                 .x = 0.0_fp,
                                 .y = -s,
                                 .z = c,
                             }}};
        } break;
        case Axis::Y: {
            return Matrix33{{{
                                 .x = c,
                                 .y = 0.0_fp,
                                 .z = -s,
                             },
                             {
                                 .x = 0.0_fp,
                                 .y = 1.0_fp,
                                 .z = 0.0_fp,
                             },
                             {
                                 .x = s,
                                 .y = 0.0_fp,
                                 .z = c,
                             }}};
        } break;
        case Axis::Z: {
            return Matrix33{{{
                                 .x = c,
                                 .y = s,
                                 .z = 0.0_fp,
                             },
                             {
                                 .x = -s,
                                 .y = c,
                                 .z = 0.0_fp,
                             },
                             {
                                 .x = 0.0_fp,
                                 .y = 0.0_fp,
                                 .z = 1.0_fp,
                             }}};
        } break;
    }
    __builtin_unreachable();
}

void psyqo::SoftMath::multiplyMatrix33(const Matrix33 &m1, const Matrix33 &m2, Matrix33 *out) {
    auto x0 = m1.vs[0].x * m2.vs[0].x + m1.vs[1].x * m2.vs[0].y + m1.vs[2].x * m2.vs[0].z;
    auto y0 = m1.vs[0].y * m2.vs[0].x + m1.vs[1].y * m2.vs[0].y + m1.vs[2].y * m2.vs[0].z;
    auto z0 = m1.vs[0].z * m2.vs[0].x + m1.vs[1].z * m2.vs[0].y + m1.vs[2].z * m2.vs[0].z;
    auto x1 = m1.vs[0].x * m2.vs[1].x + m1.vs[1].x * m2.vs[1].y + m1.vs[2].x * m2.vs[1].z;
    auto y1 = m1.vs[0].y * m2.vs[1].x + m1.vs[1].y * m2.vs[1].y + m1.vs[2].y * m2.vs[1].z;
    auto z1 = m1.vs[0].z * m2.vs[1].x + m1.vs[1].z * m2.vs[1].y + m1.vs[2].z * m2.vs[1].z;
    auto x2 = m1.vs[0].x * m2.vs[2].x + m1.vs[1].x * m2.vs[2].y + m1.vs[2].x * m2.vs[2].z;
    auto y2 = m1.vs[0].y * m2.vs[2].x + m1.vs[1].y * m2.vs[2].y + m1.vs[2].y * m2.vs[2].z;
    auto z2 = m1.vs[0].z * m2.vs[2].x + m1.vs[1].z * m2.vs[2].y + m1.vs[2].z * m2.vs[2].z;

    out->vs[0].x = x0;
    out->vs[0].y = y0;
    out->vs[0].z = z0;
    out->vs[1].x = x1;
    out->vs[1].y = y1;
    out->vs[1].z = z1;
    out->vs[2].x = x2;
    out->vs[2].y = y2;
    out->vs[2].z = z2;
}

psyqo::Matrix33 psyqo::SoftMath::multiplyMatrix33(const Matrix33 &m1, const Matrix33 &m2) {
    auto x0 = m1.vs[0].x * m2.vs[0].x + m1.vs[1].x * m2.vs[0].y + m1.vs[2].x * m2.vs[0].z;
    auto y0 = m1.vs[0].y * m2.vs[0].x + m1.vs[1].y * m2.vs[0].y + m1.vs[2].y * m2.vs[0].z;
    auto z0 = m1.vs[0].z * m2.vs[0].x + m1.vs[1].z * m2.vs[0].y + m1.vs[2].z * m2.vs[0].z;
    auto x1 = m1.vs[0].x * m2.vs[1].x + m1.vs[1].x * m2.vs[1].y + m1.vs[2].x * m2.vs[1].z;
    auto y1 = m1.vs[0].y * m2.vs[1].x + m1.vs[1].y * m2.vs[1].y + m1.vs[2].y * m2.vs[1].z;
    auto z1 = m1.vs[0].z * m2.vs[1].x + m1.vs[1].z * m2.vs[1].y + m1.vs[2].z * m2.vs[1].z;
    auto x2 = m1.vs[0].x * m2.vs[2].x + m1.vs[1].x * m2.vs[2].y + m1.vs[2].x * m2.vs[2].z;
    auto y2 = m1.vs[0].y * m2.vs[2].x + m1.vs[1].y * m2.vs[2].y + m1.vs[2].y * m2.vs[2].z;
    auto z2 = m1.vs[0].z * m2.vs[2].x + m1.vs[1].z * m2.vs[2].y + m1.vs[2].z * m2.vs[2].z;

    return Matrix33{{{.x = x0, .y = y0, .z = z0}, {.x = x1, .y = y1, .z = z1}, {.x = x2, .y = y2, .z = z2}}};
}

void psyqo::SoftMath::scaleMatrix33(Matrix33 *m, psyqo::FixedPoint<> s) {
    m->vs[0].x = m->vs[0].x * s;
    m->vs[0].y = m->vs[0].y * s;
    m->vs[0].z = m->vs[0].z * s;
    m->vs[1].x = m->vs[1].x * s;
    m->vs[1].y = m->vs[1].y * s;
    m->vs[1].z = m->vs[1].z * s;
    m->vs[2].x = m->vs[2].x * s;
    m->vs[2].y = m->vs[2].y * s;
    m->vs[2].z = m->vs[2].z * s;
}

void psyqo::SoftMath::matrixVecMul3(const Matrix33 &m, const Vec3 &v, Vec3 *out) {
    auto x = v.x;
    auto y = v.y;
    auto z = v.z;
    auto mx1 = m.vs[0].x;
    auto my1 = m.vs[0].y;
    auto mz1 = m.vs[0].z;
    auto mx2 = m.vs[1].x;
    auto my2 = m.vs[1].y;
    auto mz2 = m.vs[1].z;
    auto mx3 = m.vs[2].x;
    auto my3 = m.vs[2].y;
    auto mz3 = m.vs[2].z;
    auto nx1 = x * mx1;
    auto ny1 = y * my1;
    auto nz1 = z * mz1;
    auto nx2 = x * mx2;
    auto ny2 = y * my2;
    auto nz2 = z * mz2;
    auto nx3 = x * mx3;
    auto ny3 = y * my3;
    auto nz3 = z * mz3;
    auto nx = nx1 + ny1 + nz1;
    auto ny = nx2 + ny2 + nz2;
    auto nz = nx3 + ny3 + nz3;
    out->x = nx;
    out->y = ny;
    out->z = nz;
}

void psyqo::SoftMath::matrixVecMul3xy(const Matrix33 &m, const Vec3 &v, Vec2 *out) {
    auto x = v.x;
    auto y = v.y;
    auto z = v.z;
    auto mx1 = m.vs[0].x;
    auto my1 = m.vs[0].y;
    auto mz1 = m.vs[0].z;
    auto mx2 = m.vs[1].x;
    auto my2 = m.vs[1].y;
    auto mz2 = m.vs[1].z;
    auto nx1 = x * mx1;
    auto ny1 = y * my1;
    auto nz1 = z * mz1;
    auto nx2 = x * mx2;
    auto ny2 = y * my2;
    auto nz2 = z * mz2;
    auto nx = nx1 + ny1 + nz1;
    auto ny = nx2 + ny2 + nz2;
    out->x = nx;
    out->y = ny;
}

psyqo::FixedPoint<> psyqo::SoftMath::matrixVecMul3z(const Matrix33 &m, const Vec3 &v) {
    auto x = v.x;
    auto y = v.y;
    auto z = v.z;
    auto mx3 = m.vs[2].x;
    auto my3 = m.vs[2].y;
    auto mz3 = m.vs[2].z;
    auto nx3 = x * mx3;
    auto ny3 = y * my3;
    auto nz3 = z * mz3;
    return nx3 + ny3 + nz3;
}

void psyqo::SoftMath::crossProductVec3(const Vec3 &v1, const Vec3 &v2, Vec3 *out) {
    auto x1 = v1.x;
    auto y1 = v1.y;
    auto z1 = v1.z;
    auto x2 = v2.x;
    auto y2 = v2.y;
    auto z2 = v2.z;
    auto nx = y1 * z2 - z1 * y2;
    auto ny = z1 * x2 - x1 * z2;
    auto nz = x1 * y2 - y1 * x2;
    out->x = nx;
    out->y = ny;
    out->z = nz;
}

psyqo::Vec3 psyqo::SoftMath::crossProductVec3(const Vec3 &v1, const Vec3 &v2) {
    Vec3 out;
    auto x1 = v1.x;
    auto y1 = v1.y;
    auto z1 = v1.z;
    auto x2 = v2.x;
    auto y2 = v2.y;
    auto z2 = v2.z;
    auto nx = y1 * z2 - z1 * y2;
    auto ny = z1 * x2 - x1 * z2;
    auto nz = x1 * y2 - y1 * x2;
    out.x = nx;
    out.y = ny;
    out.z = nz;
    return out;
}

psyqo::FixedPoint<> psyqo::SoftMath::matrixDeterminant3(const Matrix33 &m) {
    auto x1 = m.vs[0].x;
    auto y1 = m.vs[0].y;
    auto z1 = m.vs[0].z;
    auto x2 = m.vs[1].x;
    auto y2 = m.vs[1].y;
    auto z2 = m.vs[1].z;
    auto x3 = m.vs[2].x;
    auto y3 = m.vs[2].y;
    auto z3 = m.vs[2].z;
    auto nx = x1 * (y2 * z3 - z2 * y3);
    auto ny = y1 * (x2 * z3 - z2 * x3);
    auto nz = z1 * (x2 * y3 - y2 * x3);
    return nx - ny + nz;
}

namespace {

// floor(log2(v)) for v >= 1. The R3000A has no count-leading-zeros instruction, so
// this is a five-compare binary search rather than a CLZ; keeping it here is what
// lets SoftMath stay off the GTE.
constexpr unsigned floorLog2(uint32_t v) {
    unsigned e = 0;
    if (v >= (1u << 16)) {
        v >>= 16;
        e += 16;
    }
    if (v >= (1u << 8)) {
        v >>= 8;
        e += 8;
    }
    if (v >= (1u << 4)) {
        v >>= 4;
        e += 4;
    }
    if (v >= (1u << 2)) {
        v >>= 2;
        e += 2;
    }
    if (v >= (1u << 1)) {
        e += 1;
    }
    return e;
}

// A seed for 1/sqrt of a reduced x in [0.25, 1), as 0.32, in 2.30: 1.6 for the
// lower half and 1.2 for the upper, both inside what four steps close.
constexpr uint32_t reducedSeed(uint32_t xr) { return xr < (1u << 31) ? 1717986918u : 1288490189u; }

// Four Newton steps on y = 1/sqrt(xr), xr in 0.32, y in 2.30.
uint32_t reducedInverseRoot(uint32_t xr, uint32_t yr) {
    for (unsigned i = 0; i < 4; i++) {
        uint32_t y2 = (static_cast<uint64_t>(yr) * yr) >> 32;  // 4.28
        uint32_t t = (static_cast<uint64_t>(xr) * y2) >> 32;   // 4.28
        uint32_t f = (3u << 27) - (t >> 1);                    // 4.28
        yr = (static_cast<uint64_t>(yr) * f) >> 28;            // 2.30
    }
    return yr;
}

}  // namespace

uint32_t psyqo::SoftMath::integerSquareRoot(uint32_t x) { return static_cast<uint32_t>(isqrt(x)); }

psyqo::FixedPoint<> psyqo::SoftMath::squareRoot(psyqo::FixedPoint<> x, psyqo::FixedPoint<> y) {
    // sqrt(x) = x * 1/sqrt(x), on the same reduced range as inverseSquareRoot
    // but in both directions: x * 4^-k is in [0.25, 1) for some k in [-5, 10],
    // exactly, and sqrt(x) = 2^k * sqrt(x * 4^-k). That leaves no divide and no
    // loop, so the hint is not needed.
    (void)y;
    if (x.raw() <= 1) return 0;
    int k = (static_cast<int>(floorLog2(static_cast<uint32_t>(x.value))) - 10) >> 1;
    uint32_t xr = static_cast<uint32_t>(x.value) << (20 - 2 * k);
    uint32_t s = (static_cast<uint64_t>(xr) * reducedInverseRoot(xr, reducedSeed(xr))) >> 32;  // 2.30
    unsigned shift = 18 - k;
    return FixedPoint<>(static_cast<int32_t>((s + (1u << (shift - 1))) >> shift), FixedPoint<>::RAW);
}

psyqo::FixedPoint<> psyqo::SoftMath::inverseSquareRoot(psyqo::FixedPoint<> x) {
    // x is about 2^(e-12) with e = floor(log2(raw)), so 1/sqrt(x) is about 2^((12-e)/2).
    // Halving the exponent lands within an octave of the root everywhere, which is what
    // four Newton steps can actually close; an odd exponent takes the sqrt(2) half-step
    // rather than rounding to a whole octave.
    if (x.value <= 0) return 0.0_fp;
    int k = 12 - static_cast<int>(floorLog2(static_cast<uint32_t>(x.value)));
    int h = k >> 1;
    int32_t seed = (h >= 0) ? static_cast<int32_t>(1u << (12 + h)) : static_cast<int32_t>(4096 >> (-h));
    if (k & 1) seed = static_cast<int32_t>((static_cast<int64_t>(seed) * 5793) >> 12);
    if (seed < 1) seed = 1;
    FixedPoint<> y;
    y.value = seed;
    return inverseSquareRoot(x, y);
}

psyqo::FixedPoint<> psyqo::SoftMath::inverseSquareRoot(psyqo::FixedPoint<> x, psyqo::FixedPoint<> y) {
    // Newton method, using f(y) = 1/y² - x
    // Meaning we want to calculate y - f(y)/f'(y)
    // which expands into (y * (3 - xy²)) / 2, and simplifies to y * (3/2 - x/2 * y²)

    // In 20.12, y = 1/sqrt(x) runs out of fractional bits once x is past 1,
    // so that range is reduced instead: x / 4^k lands in [0.25, 1), where
    // 1/sqrt is in (1, 2], and 1/sqrt(x) = 2^-k / sqrt(x / 4^k). The reduced
    // x fits in 0.32 with no bits lost, so the iteration runs there in
    // unsigned fixed point with y in 2.30, each product one multu.
    if (x.value >= 4096) {
        unsigned k = (floorLog2(static_cast<uint32_t>(x.value)) - 10) >> 1;
        uint32_t xr = static_cast<uint32_t>(x.value) << (20 - 2 * k);
        // The hint scales the other way. Four steps only close a seed inside
        // the basin, x * y² < 3, and close it slowly from either side of it:
        // a hint with x * y² outside [0.625, 1.25], or one that would not
        // survive the shift, is replaced by 1.6 or 1.2 for the two halves of
        // [0.25, 1), which four steps close everywhere in their half.
        uint32_t yr = reducedSeed(xr);
        if (y.value > 0 && y.value < (16384 >> k)) {
            uint32_t s = static_cast<uint32_t>(y.value) << (18 + k);
            uint32_t t = (static_cast<uint64_t>(xr) * ((static_cast<uint64_t>(s) * s) >> 32)) >> 32;
            if (t >= (5u << 25) && t <= (5u << 26)) yr = s;
        }
        yr = reducedInverseRoot(xr, yr);
        unsigned shift = 18 + k;
        return FixedPoint<>(static_cast<int32_t>((yr + (1u << (shift - 1))) >> shift), FixedPoint<>::RAW);
    }

    y *= (1.5_fp - (x * y * y) / 2);
    y *= (1.5_fp - (x * y * y) / 2);
    y *= (1.5_fp - (x * y * y) / 2);
    y *= (1.5_fp - (x * y * y) / 2);

    return y;
}

namespace {

// The sum of three squared components overflows 20.12 once a length passes about
// 724, so reduce the vector first: shift every component right by the returned
// amount, work with that, then scale the length back. The reduction keeps the
// largest component at or below 256.0, where three squares still fit a signed
// 32-bit value. An ordinary vector (largest component below 256.0) costs three
// absolute values, two ors and one compare, and is left untouched.
unsigned reductionShift(const psyqo::Vec3 &v) {
    auto mag = [](int32_t r) -> uint32_t { return r < 0 ? (0u - uint32_t(r)) : uint32_t(r); };
    uint32_t m = mag(v.x.raw()) | mag(v.y.raw()) | mag(v.z.raw());
    constexpr uint32_t limit = 1u << 20;  // 256.0 in 20.12
    if (m <= limit) return 0;
    return floorLog2(m) - 19;
}

psyqo::Vec3 reducedVec3(const psyqo::Vec3 &v, unsigned shift) {
    return {psyqo::FixedPoint<>(v.x.raw() >> shift, psyqo::FixedPoint<>::RAW),
            psyqo::FixedPoint<>(v.y.raw() >> shift, psyqo::FixedPoint<>::RAW),
            psyqo::FixedPoint<>(v.z.raw() >> shift, psyqo::FixedPoint<>::RAW)};
}

}  // namespace

psyqo::FixedPoint<> psyqo::SoftMath::normOfVec3(const Vec3 &v) {
    unsigned shift = reductionShift(v);
    Vec3 r = reducedVec3(v, shift);
    auto s = r.x * r.x + r.y * r.y + r.z * r.z;
    return squareRoot(s) << shift;
}

void psyqo::SoftMath::normalizeVec3(Vec3 *v) {
    unsigned shift = reductionShift(*v);
    Vec3 r = reducedVec3(*v, shift);
    auto s = r.x * r.x + r.y * r.y + r.z * r.z;
    // squareRoot returns 0 for a small enough argument, and dividing by that
    // traps rather than producing a number, so a short vector took the whole
    // program down. Short is not exotic input: the normalised difference of two
    // nearby points is short by construction. A vector with no length has no
    // direction either, so leave it alone rather than inventing one.
    auto root = squareRoot(s);
    if (root.raw() == 0) return;
    // The shift cancels, so the reduced components over the reduced length are
    // the unit vector. One division gives the reciprocal with 32 bits, where a
    // 20.12 one has only a few left for a long vector, and three more divisions
    // would each go through the slow 64-bit path.
    uint32_t reciprocal = 0xffffffffu / uint32_t(root.raw());
    auto divide = [reciprocal](FixedPoint<> f) {
        int32_t raw = f.raw();
        uint32_t magnitude = raw < 0 ? (0u - uint32_t(raw)) : uint32_t(raw);
        int32_t result = int32_t((uint64_t(magnitude) * reciprocal + (1u << 19)) >> 20);
        return FixedPoint<>(raw < 0 ? -result : result, FixedPoint<>::RAW);
    };
    v->x = divide(r.x);
    v->y = divide(r.y);
    v->z = divide(r.z);
}

void psyqo::SoftMath::fastNormalizeVec3(Vec3 *v) {
    unsigned shift = reductionShift(*v);
    Vec3 r = reducedVec3(*v, shift);
    auto s = r.x * r.x + r.y * r.y + r.z * r.z;
    if (s.raw() == 0) return;
    auto ir = inverseSquareRoot(s);
    v->x = r.x * ir;
    v->y = r.y * ir;
    v->z = r.z * ir;
}

void psyqo::SoftMath::project(const Vec3 *v, FixedPoint<> h, Vec2 *out) {
    auto x = v->x;
    auto y = v->y;
    auto z = v->z;
    auto r = h / z;
    x *= r;
    y *= r;
    out->x = x;
    out->y = y;
}
