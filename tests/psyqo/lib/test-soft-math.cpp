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

#include <type_traits>

#include "psyqo/soft-math.hh"
#include "snitch_all.hpp"

using namespace psyqo;
using namespace psyqo::trig_literals;
using namespace psyqo::fixed_point_literals;

static Trig<> trig;

static void requireIdentityMatrix33(const Matrix33& m) {
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            if (i == j) {
                REQUIRE(m.vs[i].get(j).integer() == 1);
            } else {
                REQUIRE(m.vs[i].get(j).raw() == 0);
            }
        }
    }
}

// --- Rotation matrices ---

TEST_CASE("Rotation matrix at angle 0 is identity") {
    auto m = SoftMath::generateRotationMatrix33(0.0_pi, SoftMath::Axis::X, trig);
    requireIdentityMatrix33(m);
}

TEST_CASE("Rotation matrix Y-axis at 0 is identity") {
    auto m = SoftMath::generateRotationMatrix33(0.0_pi, SoftMath::Axis::Y, trig);
    requireIdentityMatrix33(m);
}

TEST_CASE("Rotation matrix Z-axis at 0 is identity") {
    auto m = SoftMath::generateRotationMatrix33(0.0_pi, SoftMath::Axis::Z, trig);
    requireIdentityMatrix33(m);
}

// --- Matrix multiplication ---

TEST_CASE("Matrix multiply with identity") {
    auto id = SoftMath::generateRotationMatrix33(0.0_pi, SoftMath::Axis::X, trig);
    auto rot = SoftMath::generateRotationMatrix33(0.25_pi, SoftMath::Axis::Z, trig);
    auto result = SoftMath::multiplyMatrix33(id, rot);
    // Result should equal rot
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            auto diff = result.vs[i].get(j).raw() - rot.vs[i].get(j).raw();
            REQUIRE(diff >= -2);
            REQUIRE(diff <= 2);
        }
    }
}

// --- Matrix-vector multiplication ---

TEST_CASE("Identity matrix * vector = vector") {
    auto id = SoftMath::generateRotationMatrix33(0.0_pi, SoftMath::Axis::X, trig);
    Vec3 v;
    v.x = 3.0;
    v.y = 4.0;
    v.z = 5.0;
    Vec3 out;
    SoftMath::matrixVecMul3(id, v, &out);
    REQUIRE(out.x.integer() == 3);
    REQUIRE(out.y.integer() == 4);
    REQUIRE(out.z.integer() == 5);
}

TEST_CASE("Matrix-vector XY extraction") {
    auto id = SoftMath::generateRotationMatrix33(0.0_pi, SoftMath::Axis::X, trig);
    Vec3 v;
    v.x = 7.0;
    v.y = 11.0;
    v.z = 13.0;
    Vec2 out;
    SoftMath::matrixVecMul3xy(id, v, &out);
    REQUIRE(out.x.integer() == 7);
    REQUIRE(out.y.integer() == 11);
}

TEST_CASE("Matrix-vector Z extraction") {
    auto id = SoftMath::generateRotationMatrix33(0.0_pi, SoftMath::Axis::X, trig);
    Vec3 v;
    v.x = 7.0;
    v.y = 11.0;
    v.z = 13.0;
    auto z = SoftMath::matrixVecMul3z(id, v);
    REQUIRE(z.integer() == 13);
}

// --- Cross product ---

TEST_CASE("Cross product of basis vectors") {
    // X x Y = Z
    auto result = SoftMath::crossProductVec3(Vec3::RIGHT(), Vec3::UP());
    REQUIRE(result.x.raw() == 0);
    REQUIRE(result.y.raw() == 0);
    REQUIRE(result.z.integer() == 1);
}

TEST_CASE("Cross product anti-commutativity") {
    Vec3 a;
    a.x = 1.0;
    a.y = 2.0;
    a.z = 3.0;
    Vec3 b;
    b.x = 4.0;
    b.y = 5.0;
    b.z = 6.0;
    auto ab = SoftMath::crossProductVec3(a, b);
    auto ba = SoftMath::crossProductVec3(b, a);
    // a x b = -(b x a)
    REQUIRE(ab.x.raw() == -ba.x.raw());
    REQUIRE(ab.y.raw() == -ba.y.raw());
    REQUIRE(ab.z.raw() == -ba.z.raw());
}

TEST_CASE("Cross product of parallel vectors is zero") {
    Vec3 a;
    a.x = 1.0;
    a.y = 2.0;
    a.z = 3.0;
    Vec3 b;
    b.x = 2.0;
    b.y = 4.0;
    b.z = 6.0;
    auto result = SoftMath::crossProductVec3(a, b);
    REQUIRE(result.x.raw() == 0);
    REQUIRE(result.y.raw() == 0);
    REQUIRE(result.z.raw() == 0);
}

// --- Determinant ---

TEST_CASE("Identity matrix determinant is 1") {
    auto id = SoftMath::generateRotationMatrix33(0.0_pi, SoftMath::Axis::X, trig);
    auto det = SoftMath::matrixDeterminant3(id);
    REQUIRE(det.integer() == 1);
}

TEST_CASE("Rotation matrix determinant is 1") {
    auto m = SoftMath::generateRotationMatrix33(0.25_pi, SoftMath::Axis::Z, trig);
    auto det = SoftMath::matrixDeterminant3(m);
    auto diff = det.raw() - (1 << 12);
    // Allow some fixed-point error
    REQUIRE(diff >= -20);
    REQUIRE(diff <= 20);
}

// --- Square root ---

TEST_CASE("Square root of 4 is 2") {
    FixedPoint<> x = 4.0;
    auto r = SoftMath::squareRoot(x);
    auto diff = r.raw() - FixedPoint<>(2.0).raw();
    REQUIRE(diff >= -5);
    REQUIRE(diff <= 5);
}

TEST_CASE("Square root of 1 is 1") {
    FixedPoint<> x = 1.0;
    auto r = SoftMath::squareRoot(x);
    auto diff = r.raw() - FixedPoint<>(1.0).raw();
    REQUIRE(diff >= -2);
    REQUIRE(diff <= 2);
}

TEST_CASE("Square root of 9 is 3") {
    FixedPoint<> x = 9.0;
    auto r = SoftMath::squareRoot(x);
    auto diff = r.raw() - FixedPoint<>(3.0).raw();
    REQUIRE(diff >= -5);
    REQUIRE(diff <= 5);
}

// --- Norm ---

TEST_CASE("Norm of unit vectors is 1") {
    auto n = SoftMath::normOfVec3(Vec3::RIGHT());
    auto diff = n.raw() - (1 << 12);
    REQUIRE(diff >= -5);
    REQUIRE(diff <= 5);
}

TEST_CASE("Norm of (3, 4, 0) is 5") {
    Vec3 v;
    v.x = 3.0;
    v.y = 4.0;
    v.z = 0.0;
    auto n = SoftMath::normOfVec3(v);
    auto diff = n.raw() - FixedPoint<>(5.0).raw();
    REQUIRE(diff >= -10);
    REQUIRE(diff <= 10);
}

// --- Normalization ---

TEST_CASE("Normalized vector has unit length") {
    Vec3 v;
    v.x = 3.0;
    v.y = 4.0;
    v.z = 0.0;
    SoftMath::normalizeVec3(&v);
    auto n = SoftMath::normOfVec3(v);
    auto diff = n.raw() - (1 << 12);
    REQUIRE(diff >= -20);
    REQUIRE(diff <= 20);
}

// --- Scale ---

TEST_CASE("Matrix scale") {
    auto m = SoftMath::generateRotationMatrix33(0.0_pi, SoftMath::Axis::X, trig);
    SoftMath::scaleMatrix33(&m, FixedPoint<>(2.0));
    REQUIRE(m.vs[0].x.integer() == 2);
    REQUIRE(m.vs[1].y.integer() == 2);
    REQUIRE(m.vs[2].z.integer() == 2);
}

// --- Projection ---

TEST_CASE("Perspective projection") {
    Vec3 v;
    v.x = 10.0;
    v.y = 20.0;
    v.z = 5.0;
    FixedPoint<> h = 1.0;
    Vec2 out;
    SoftMath::project(&v, h, &out);
    // out.x = v.x * h / v.z = 10/5 = 2
    // out.y = v.y * h / v.z = 20/5 = 4
    REQUIRE(out.x.integer() == 2);
    REQUIRE(out.y.integer() == 4);
}

// Short vectors used to trap. normalizeVec3 divides by squareRoot(s), and
// squareRoot returns 0 once its argument is small enough, so the division
// raised rather than returning anything. The normalised difference of two
// nearby points is short by construction, so this is ordinary input.
TEST_CASE("SoftMath normalizeVec3 survives short vectors") {
    const Vec3 shorts[] = {
        {0.01_fp, -0.02_fp, 0.015_fp},
        {0.002_fp, 0.002_fp, 0.002_fp},
        {0.0005_fp, 0.0_fp, 0.0_fp},
        {0.0_fp, 0.0_fp, 0.0_fp},
    };
    for (const auto& in : shorts) {
        Vec3 v = in;
        SoftMath::normalizeVec3(&v);
        // Either normalised, or left alone because it had no direction to find.
        auto sq = v.x * v.x + v.y * v.y + v.z * v.z;
        bool unit = sq.raw() > 4096 - 256 && sq.raw() < 4096 + 256;
        bool untouched = v.x.raw() == in.x.raw() && v.y.raw() == in.y.raw() && v.z.raw() == in.z.raw();
        REQUIRE((unit || untouched));
    }
}

TEST_CASE("SoftMath fastNormalizeVec3 survives short vectors") {
    Vec3 v = {0.0_fp, 0.0_fp, 0.0_fp};
    SoftMath::fastNormalizeVec3(&v);
    REQUIRE(v.x.raw() == 0);
}

// A squared length sums three components in 20.12 and overflows once a length
// passes about 724, which used to make norm read zero and normalize either
// leave the vector alone or zero it. The functions now reduce the vector first.
TEST_CASE("SoftMath normOfVec3 past a length of 724") {
    Vec3 v{FixedPoint<>(1000.0), FixedPoint<>(0.0), FixedPoint<>(0.0)};
    REQUIRE(SoftMath::normOfVec3(v).integer() == 1000);
    Vec3 w{FixedPoint<>(725.0), FixedPoint<>(0.0), FixedPoint<>(0.0)};
    REQUIRE(SoftMath::normOfVec3(w).integer() == 725);
    Vec3 u{FixedPoint<>(900.0), FixedPoint<>(1200.0), FixedPoint<>(0.0)};  // 3-4-5 scaled
    REQUIRE(SoftMath::normOfVec3(u).integer() == 1500);
}

TEST_CASE("SoftMath normalizeVec3 is accurate for long vectors") {
    for (int32_t len : {100, 300, 700, 1500}) {
        Vec3 v{FixedPoint<>(int32_t(len) * 3, int32_t(0)), FixedPoint<>(int32_t(len) * 4, int32_t(0)),
               FixedPoint<>(int32_t(0), int32_t(0))};
        SoftMath::normalizeVec3(&v);
        auto n = SoftMath::normOfVec3(v);
        auto diff = n.raw() - (1 << 12);
        REQUIRE(diff >= -40);
        REQUIRE(diff <= 40);
    }
}

TEST_CASE("SoftMath normalizeVec3 gives each component to a few units") {
    // A 2, -3, 6 vector, whose length is 7 times its scale.
    for (int32_t scale : {40, 4096, 30 * 4096, 100 * 4096, 1000 * 4096, 80000 * 4096}) {
        CAPTURE(scale);
        Vec3 v{FixedPoint<>(scale * 2, FixedPoint<>::RAW), FixedPoint<>(scale * -3, FixedPoint<>::RAW),
               FixedPoint<>(scale * 6, FixedPoint<>::RAW)};
        SoftMath::normalizeVec3(&v);
        // The squared length of the shortest one has few bits left.
        int32_t slack = scale == 40 ? 150 : 3;
        auto near = [slack](FixedPoint<> value, int32_t expected) {
            return value.raw() - expected <= slack && expected - value.raw() <= slack;
        };
        CHECK(near(v.x, 1170));
        CHECK(near(v.y, -1755));
        CHECK(near(v.z, 3511));
    }
}

TEST_CASE("SoftMath fastNormalizeVec3 past a length of 724 is nonzero and unit-ish") {
    Vec3 v{FixedPoint<>(1000.0), FixedPoint<>(0.0), FixedPoint<>(0.0)};
    SoftMath::fastNormalizeVec3(&v);
    REQUIRE(v.x.raw() > 3800);
    REQUIRE(v.x.raw() < 4300);
}

// --- Inverse square root ---

// Within 33/64 of a raw unit of 1/sqrt(x), so rounded to the nearest except
// within 1/64 of a tie: (64r - 33)² x <= 2^48 <= (64r + 33)² x, with every
// value in raw 20.12. r² x stays near 2^36 for any x, so this cannot overflow.
static bool nearInverseRoot(int32_t x, int32_t r) {
    if (r <= 0) return false;
    uint64_t lo = uint64_t(64 * r - 33) * uint64_t(64 * r - 33) * uint64_t(x);
    uint64_t hi = uint64_t(64 * r + 33) * uint64_t(64 * r + 33) * uint64_t(x);
    return lo <= (uint64_t(1) << 48) && (uint64_t(1) << 48) <= hi;
}

TEST_CASE("inverseSquareRoot for x >= 1 is within 33/64 of a raw unit") {
    // Geometric steps from 1.0 to the largest 20.12 value, so every octave is
    // covered, including the near-unit squared lengths normalizeVec3 feeds it.
    unsigned failures = 0;
    for (int64_t x = 4096; x <= 0x7fffffff; x += x / 64 + 1) {
        FixedPoint<> fx(int32_t(x), FixedPoint<>::RAW);
        if (!nearInverseRoot(x, SoftMath::inverseSquareRoot(fx).raw())) failures++;
    }
    REQUIRE(failures == 0u);
}

TEST_CASE("inverseSquareRoot for x >= 1 does not depend on a good hint") {
    // The hint is only a starting point: one outside the Newton basin, not
    // positive at all, or anywhere from half to twice the root, must not
    // change the answer.
    const FixedPoint<> hints[] = {
        FixedPoint<>(1, FixedPoint<>::RAW), 1.0_fp, 64.0_fp, 0.0_fp, -1.0_fp,
    };
    unsigned failures = 0;
    for (int64_t x = 4096; x <= 0x7fffffff; x += x / 16 + 1) {
        FixedPoint<> fx(int32_t(x), FixedPoint<>::RAW);
        for (auto h : hints) {
            if (!nearInverseRoot(x, SoftMath::inverseSquareRoot(fx, h).raw())) failures++;
        }
        int32_t root = SoftMath::inverseSquareRoot(fx).raw();
        for (int32_t m = 32; m <= 128; m += 3) {
            FixedPoint<> h(root * m / 64, FixedPoint<>::RAW);
            if (!nearInverseRoot(x, SoftMath::inverseSquareRoot(fx, h).raw())) failures++;
        }
    }
    REQUIRE(failures == 0u);
}

TEST_CASE("inverseSquareRoot of a near-unit squared length") {
    // 0x147b = 1.28, a squared length seen from a nearly-normalised vector.
    auto r = SoftMath::inverseSquareRoot(FixedPoint<>(0x147b, FixedPoint<>::RAW));
    REQUIRE(r.raw() == 3620);
    REQUIRE(SoftMath::inverseSquareRoot(1.0_fp).raw() == 4096);
    REQUIRE(SoftMath::inverseSquareRoot(4.0_fp).raw() == 2048);
    REQUIRE(SoftMath::inverseSquareRoot(100.0_fp).raw() == 410);
    // A hint at the low edge of what is accepted still converges.
    FixedPoint<> x(4097, FixedPoint<>::RAW);
    REQUIRE(SoftMath::inverseSquareRoot(x, FixedPoint<>(2508, FixedPoint<>::RAW)).raw() == 4096);
    REQUIRE(SoftMath::inverseSquareRoot(x, 1.0_fp).raw() == 4096);
}

TEST_CASE("squareRoot is within 33/64 of a raw unit") {
    // (64r - 33)² <= 2^24 x <= (64r + 33)², raw 20.12 throughout, from the
    // smallest input it does not return 0 for.
    unsigned failures = 0;
    for (int64_t x = 2; x <= 0x7fffffff; x += x / 64 + 1) {
        int64_t r = SoftMath::squareRoot(FixedPoint<>(int32_t(x), FixedPoint<>::RAW)).raw();
        uint64_t lo = r > 0 ? uint64_t(64 * r - 33) * uint64_t(64 * r - 33) : 0;
        uint64_t hi = uint64_t(64 * r + 33) * uint64_t(64 * r + 33);
        uint64_t v = uint64_t(x) << 24;
        if (r <= 0 || lo > v || v > hi) failures++;
    }
    REQUIRE(failures == 0u);
}

// --- Integer square root ---

namespace {
uint32_t referenceIsqrt(uint32_t v) {
    uint32_t root = 0;
    uint32_t bit = 1u << 30;
    while (bit > v) bit >>= 2;
    while (bit != 0) {
        if (v >= root + bit) {
            v -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
        bit >>= 2;
    }
    return root;
}
}  // namespace

TEST_CASE("Integer square root of small values") {
    REQUIRE(SoftMath::squareRoot(0u) == 0u);
    REQUIRE(SoftMath::squareRoot(1u) == 1u);
    REQUIRE(SoftMath::squareRoot(2u) == 1u);
    REQUIRE(SoftMath::squareRoot(3u) == 1u);
    REQUIRE(SoftMath::squareRoot(4u) == 2u);
    REQUIRE(SoftMath::squareRoot(5u) == 2u);
    REQUIRE(SoftMath::squareRoot(8u) == 2u);
    REQUIRE(SoftMath::squareRoot(9u) == 3u);
}

TEST_CASE("Integer square root of the largest input") { REQUIRE(SoftMath::squareRoot(0xffffffffu) == 65535u); }

TEST_CASE("Integer square root of perfect squares and their neighbours") {
    unsigned failures = 0;
    // Both ends dense, every 61st root in between: every root bit length is still hit.
    for (uint32_t r = 1; r <= 65535; r++) {
        if (r > 1024 && r < 64512 && (r % 61) != 0) continue;
        uint32_t sq = r * r;
        if (SoftMath::squareRoot(sq) != r) failures++;
        if (SoftMath::squareRoot(sq - 1) != r - 1) failures++;
        if (sq != 0xffffffffu && SoftMath::squareRoot(sq + 1) != r) failures++;
    }
    REQUIRE(failures == 0u);
}

TEST_CASE("Integer square root matches a reference over a stride sweep") {
    unsigned failures = 0;
    for (uint32_t x = 0; x < 4096; x++) {
        if (SoftMath::squareRoot(x) != referenceIsqrt(x)) failures++;
    }
    uint32_t x = 0;
    // An odd stride of about 2^32 / 4000 walks the whole 32-bit range.
    for (unsigned i = 0; i < 4000; i++, x += 1073741u) {
        if (SoftMath::squareRoot(x) != referenceIsqrt(x)) failures++;
    }
    REQUIRE(failures == 0u);
}

TEST_CASE("Square root overloads resolve by argument type") {
    static_assert(std::is_same_v<decltype(SoftMath::squareRoot(49)), FixedPoint<>>);
    static_assert(std::is_same_v<decltype(SoftMath::squareRoot(49u)), unsigned>);
    static_assert(std::is_same_v<decltype(SoftMath::squareRoot(uint32_t(49))), uint32_t>);
    static_assert(std::is_same_v<decltype(SoftMath::squareRoot(uint16_t(49))), uint16_t>);
    uint32_t i = SoftMath::squareRoot(49u);
    REQUIRE(i == 7u);
    FixedPoint<> l = SoftMath::squareRoot(49);
    auto ldiff = l.raw() - FixedPoint<>(7.0).raw();
    REQUIRE(ldiff >= -5);
    REQUIRE(ldiff <= 5);
    FixedPoint<> f = SoftMath::squareRoot(FixedPoint<>(4.0));
    auto diff = f.raw() - FixedPoint<>(2.0).raw();
    REQUIRE(diff >= -5);
    REQUIRE(diff <= 5);
}
