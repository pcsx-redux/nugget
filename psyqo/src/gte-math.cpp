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

#include "psyqo/gte-math.hh"

#include "psyqo/soft-math.hh"

using namespace psyqo::fixed_point_literals;

// Everything else in GteMath is in the header, because psyqo builds at -Os and
// GCC will not inline the GTE register accessors there - it emits jal into
// writeSafe/read, measured at up to +67% on the per-call numbers. This one is
// out of line only because it calls into SoftMath for the Newton refinement,
// and the refinement is arithmetic rather than register traffic.
namespace {

// floor(log2(v)) for v >= 1, five compares, no count-leading-zeros (the R3000A
// has none and psyqo builds with -fno-builtin).
unsigned floorLog2(uint32_t v) {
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

uint32_t absRaw(psyqo::FixedPoint<> f) {
    int32_t r = f.raw();
    return r < 0 ? (0u - uint32_t(r)) : uint32_t(r);
}

}  // namespace

void psyqo::GteMath::normalizeVec3(Vec3 *v) {
    uint32_t m = absRaw(v->x) | absRaw(v->y) | absRaw(v->z);
    // A vector of exactly zero has no direction, so pick one rather than divide
    // by zero.
    if (m == 0) {
        *v = {0.0_fp, 0.0_fp, 1.0_fp};
        return;
    }
    // Scale the largest component to about 1.0 before squaring: a short vector's
    // squared length no longer rounds to zero (which used to snap it to an axis),
    // and a long one no longer overflows. The scale cancels when the components
    // are multiplied by the inverse root, so the direction is untouched.
    int shift = 12 - int(floorLog2(m));
    auto scaled = [shift](FixedPoint<> f) {
        return FixedPoint<>(shift >= 0 ? (f.raw() << shift) : (f.raw() >> -shift), FixedPoint<>::RAW);
    };
    Vec3 r = {scaled(v->x), scaled(v->y), scaled(v->z)};
    FixedPoint<> square = r.x * r.x + r.y * r.y + r.z * r.z;
    FixedPoint<> len = SoftMath::inverseSquareRoot(square, inverseSquareRootSeed(square));
    v->x = r.x * len;
    v->y = r.y * len;
    v->z = r.z * len;
}
