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

#include "psyqo/fixed-point.hh"
#include "snitch_all.hpp"

using namespace psyqo;
using namespace psyqo::fixed_point_literals;

// --- Construction ---

TEST_CASE("FixedPoint default construction is zero") {
    FixedPoint<> a;
    REQUIRE(a.raw() == 0);
}

TEST_CASE("FixedPoint integer-fraction construction") {
    FixedPoint<> a(3, 0);
    REQUIRE(a.raw() == 3 * 4096);
    FixedPoint<> b(1, 2048);  // 1.5
    REQUIRE(b.raw() == 4096 + 2048);
}

TEST_CASE("FixedPoint consteval float construction") {
    FixedPoint<> a = 1.0;
    REQUIRE(a.raw() == 4096);
    FixedPoint<> b = 0.5;
    REQUIRE(b.raw() == 2048);
    FixedPoint<> c = -2.5;
    REQUIRE(c.raw() == -10240);
    FixedPoint<> d = 0.0;
    REQUIRE(d.raw() == 0);
}

TEST_CASE("FixedPoint raw construction") {
    FixedPoint<> a(12345, FixedPoint<>::RAW);
    REQUIRE(a.raw() == 12345);
}

TEST_CASE("FixedPoint user-defined literal") {
    auto a = 3.14_fp;
    REQUIRE(a.raw() == static_cast<int32_t>(3.14L * 4096 + 0.5));
}

// --- Rounding ---

TEST_CASE("FixedPoint integer() rounds to nearest") {
    FixedPoint<> a = 1.5;
    REQUIRE(a.integer() == 2);
    FixedPoint<> b = 1.4;
    REQUIRE(b.integer() == 1);
    FixedPoint<> c = 2.5;
    REQUIRE(c.integer() == 3);
}

TEST_CASE("FixedPoint integer() negative rounding") {
    FixedPoint<> a = -1.5;
    REQUIRE(a.integer() == -2);
    FixedPoint<> b = -1.4;
    REQUIRE(b.integer() == -1);
}

TEST_CASE("FixedPoint floor()") {
    FixedPoint<> a = 3.7;
    REQUIRE(a.floor() == 3);
    FixedPoint<> b = -3.7;
    REQUIRE(b.floor() == -4);
    FixedPoint<> c = 4.0;
    REQUIRE(c.floor() == 4);
}

TEST_CASE("FixedPoint ceil()") {
    FixedPoint<> a = 3.2;
    REQUIRE(a.ceil() == 4);
    FixedPoint<> b = -3.2;
    REQUIRE(b.ceil() == -3);
    FixedPoint<> c = 4.0;
    REQUIRE(c.ceil() == 4);
}

// --- Arithmetic ---

TEST_CASE("FixedPoint addition") {
    FixedPoint<> a = 1.5;
    FixedPoint<> b = 2.25;
    auto c = a + b;
    REQUIRE(c.raw() == a.raw() + b.raw());
}

TEST_CASE("FixedPoint addition with integer") {
    FixedPoint<> a = 1.5;
    auto b = a + 3;
    REQUIRE(b.raw() == a.raw() + 3 * 4096);
    auto c = 3 + a;
    REQUIRE(c.raw() == b.raw());
}

TEST_CASE("FixedPoint subtraction") {
    FixedPoint<> a = 5.0;
    FixedPoint<> b = 2.25;
    auto c = a - b;
    REQUIRE(c.raw() == a.raw() - b.raw());
}

TEST_CASE("FixedPoint subtraction with integer") {
    FixedPoint<> a = 5.5;
    auto b = a - 2;
    REQUIRE(b.raw() == a.raw() - 2 * 4096);
    auto c = 10 - a;
    REQUIRE(c.raw() == 10 * 4096 - a.raw());
}

TEST_CASE("FixedPoint multiplication fp*fp") {
    FixedPoint<> a = 3.0;
    FixedPoint<> b = 4.0;
    auto c = a * b;
    REQUIRE(c.integer() == 12);

    FixedPoint<> d = 1.5;
    FixedPoint<> e = 2.0;
    auto f = d * e;
    REQUIRE(f.integer() == 3);
}

TEST_CASE("FixedPoint multiplication fp*int") {
    FixedPoint<> a = 2.5;
    auto b = a * 4;
    REQUIRE(b.integer() == 10);
    auto c = 4 * a;
    REQUIRE(c.integer() == 10);
}

TEST_CASE("FixedPoint division fp/fp") {
    FixedPoint<> a = 10.0;
    FixedPoint<> b = 2.0;
    auto c = a / b;
    REQUIRE(c.integer() == 5);
}

TEST_CASE("FixedPoint division fp/int") {
    FixedPoint<> a = 10.0;
    auto b = a / 4;
    REQUIRE(b.raw() == a.raw() / 4);
}

TEST_CASE("FixedPoint unary negation") {
    FixedPoint<> a = 5.0;
    auto b = -a;
    REQUIRE(b.raw() == -a.raw());
    REQUIRE((-b).raw() == a.raw());
}

TEST_CASE("FixedPoint abs()") {
    FixedPoint<> a = -5.0;
    REQUIRE(a.abs().raw() == FixedPoint<>(5.0).raw());
    FixedPoint<> b = 3.0;
    REQUIRE(b.abs().raw() == b.raw());
}

// --- Compound assignment ---

TEST_CASE("FixedPoint compound assignment operators") {
    FixedPoint<> a = 1.0;
    a += FixedPoint<>(2.0);
    REQUIRE(a.integer() == 3);
    a -= FixedPoint<>(1.0);
    REQUIRE(a.integer() == 2);
    a *= FixedPoint<>(3.0);
    REQUIRE(a.integer() == 6);
    a /= 2;
    REQUIRE(a.integer() == 3);
}

// --- Increment/Decrement ---

TEST_CASE("FixedPoint increment/decrement") {
    FixedPoint<> a = 5.0;
    ++a;
    REQUIRE(a.integer() == 6);
    a++;
    REQUIRE(a.integer() == 7);
    --a;
    REQUIRE(a.integer() == 6);
    a--;
    REQUIRE(a.integer() == 5);
}

// --- Comparisons ---

TEST_CASE("FixedPoint comparisons") {
    FixedPoint<> a = 1.0;
    FixedPoint<> b = 2.0;
    FixedPoint<> c = 1.0;
    REQUIRE(a < b);
    REQUIRE(b > a);
    REQUIRE(a == c);
    REQUIRE(a != b);
    REQUIRE(a <= c);
    REQUIRE(a >= c);
    REQUIRE(a <= b);
}

// --- Shifts ---

TEST_CASE("FixedPoint bit shifts") {
    FixedPoint<> a = 1.0;
    auto b = a << 1;
    REQUIRE(b.raw() == a.raw() * 2);
    auto c = b >> 1;
    REQUIRE(c.raw() == a.raw());
}

// --- Boolean ---

TEST_CASE("FixedPoint boolean not") {
    FixedPoint<> a;
    REQUIRE(!a);
    FixedPoint<> b = 1.0;
    REQUIRE_FALSE(!b);
}

// --- Precision conversion ---

TEST_CASE("FixedPoint precision conversion") {
    FixedPoint<12> a = 3.5;
    FixedPoint<8> b(a);
    // 12->8 precision: shift right by 4
    REQUIRE(b.raw() == (a.raw() >> 4));

    FixedPoint<8> c(128, FixedPoint<8>::RAW);  // ~0.5 at 8-bit
    FixedPoint<12> d(c);
    // 8->12 precision: shift left by 4
    REQUIRE(d.raw() == (c.raw() << 4));
}

using S = FixedPoint<12, int16_t>;

// --- integer<U>() on negative values ---

TEST_CASE("FixedPoint integer<U>() rounds negatives to nearest") {
    REQUIRE(FixedPoint<>(-1.0).integer<int32_t>() == -1);
    REQUIRE(FixedPoint<>(-1.0).integer<int16_t>() == -1);
    REQUIRE(FixedPoint<>(-2.5).integer<int32_t>() == -3);
    REQUIRE(FixedPoint<>(-2.4).integer<int32_t>() == -2);
    REQUIRE(FixedPoint<>(100.5).integer<int32_t>() == 101);
    REQUIRE(S(-7680, S::RAW).integer<int32_t>() == -2);  // -1.875
}

// --- rounding near the type limits ---

TEST_CASE("FixedPoint int16 rounding does not wrap near the limits") {
    REQUIRE(S(-30720, S::RAW).floor() == -8);  // -7.5
    REQUIRE(S(30720, S::RAW).ceil() == 8);     // 7.5
    REQUIRE(S(31000, S::RAW).integer() == 8);  // 7.57
    using Q = FixedPoint<15, int16_t>;
    REQUIRE(Q(29491, Q::RAW).integer() == 1);  // 0.9
}

TEST_CASE("FixedPoint floor()/ceil() into a narrower type") {
    REQUIRE(FixedPoint<>(100.5).floor<int16_t>() == 100);
    REQUIRE(FixedPoint<>(100.5).ceil<int16_t>() == 101);
    REQUIRE(FixedPoint<>(-100.5).floor<int16_t>() == -101);
    REQUIRE(FixedPoint<>(-100.5).ceil<int16_t>() == -100);
}

// --- division and multiplication fixes ---

TEST_CASE("FixedPoint integer divided by fixed point") {
    REQUIRE((1 / S(2.0)).raw() == 2048);
    using D = FixedPoint<12, int32_t, 1000>;
    REQUIRE((2 / D(-1001, D::RAW)).raw() == -1998);
}

TEST_CASE("FixedPoint divided by unsigned keeps the sign") {
    REQUIRE((FixedPoint<>(-4.0) / 2u).raw() == -8192);
    FixedPoint<> a = -4.0;
    a /= 2u;
    REQUIRE(a.raw() == -8192);
}

TEST_CASE("FixedPoint int8 compound divide") {
    using B = FixedPoint<4, int8_t>;
    B a = 4.0;
    a /= B(2.0);
    REQUIRE(a.raw() == 32);
}

TEST_CASE("FixedPoint int16 multiply with a decimal scale") {
    using D = FixedPoint<8, int16_t, 100>;
    REQUIRE((D(-250, D::RAW) * D(200, D::RAW)).raw() == -500);
    REQUIRE((S(-1, S::RAW) * S(2048, S::RAW)).raw() == 0);
}

// --- constexpr-ness of the accessors ---

TEST_CASE("FixedPoint is usable in constant expressions") {
    constexpr auto h = 1 / 2.0_fp;
    static_assert(h.raw() == 2048);
    static_assert((1.0_fp).raw() == 4096);
    constexpr FixedPoint<8> n(1.0_fp);
    static_assert(n.raw() == 256);
    REQUIRE(h.raw() == 2048);
}

// --- consteval float construction: negatives and the full range ---

TEST_CASE("FixedPoint negative literals below half range") {
    S a = -7.5;
    REQUIRE(a.raw() == -30720);
    FixedPoint<> b = -300000.0;
    REQUIRE(b.raw() == -1228800000);
    FixedPoint<30> c = -1.5;
    REQUIRE(c.raw() == -1610612736);
}

TEST_CASE("FixedPoint literals at the edges of the range") {
    S lo = -8.0;
    REQUIRE(lo.raw() == -32768);
    S hi = 7.9997;
    REQUIRE(hi.raw() == 32767);
    // A literal outside the range wraps.
    S wrapped = 8.0;
    REQUIRE(wrapped.raw() == -32768);
    FixedPoint<> wrapped32 = 524288.0;
    REQUIRE(wrapped32.raw() == INT32_MIN);
}

TEST_CASE("FixedPoint floor() and ceil() at the ends of the range") {
    REQUIRE(FixedPoint<>(INT32_MAX, FixedPoint<>::RAW).ceil<int64_t>() == 524288);
    REQUIRE(FixedPoint<>(INT32_MAX, FixedPoint<>::RAW).floor() == 524287);
    REQUIRE(FixedPoint<>(INT32_MIN, FixedPoint<>::RAW).ceil() == -524288);
    REQUIRE(FixedPoint<>(INT32_MIN, FixedPoint<>::RAW).floor() == -524288);
    using One = FixedPoint<31>;
    REQUIRE(One(INT32_MIN, One::RAW).ceil<int64_t>() == -1);
    REQUIRE(One(INT32_MIN, One::RAW).floor<int64_t>() == -1);
    REQUIRE(One(INT32_MAX, One::RAW).ceil<int64_t>() == 1);
    REQUIRE(One(INT32_MAX, One::RAW).floor<int64_t>() == 0);
    REQUIRE(One(-1, One::RAW).floor<int64_t>() == -1);
    REQUIRE(One(-1, One::RAW).ceil<int64_t>() == 0);
    static_assert(FixedPoint<>(INT32_MAX, FixedPoint<>::RAW).ceil<int64_t>() == 524288);
    using U = FixedPoint<12, uint32_t>;
    REQUIRE(U(UINT32_MAX, U::RAW).ceil() == 1048576u);
}

TEST_CASE("FixedPoint divided by a large unsigned number") {
    FixedPoint<> one = 1.0;
    REQUIRE((one / UINT32_MAX).raw() == 0);
    REQUIRE((-one / UINT32_MAX).raw() == 0);
    REQUIRE((FixedPoint<>(INT32_MIN, FixedPoint<>::RAW) / 0x80000000u).raw() == -1);
    REQUIRE((-one / 2u).raw() == -2048);
    static_assert((FixedPoint<>(INT32_MIN, FixedPoint<>::RAW) / 1u).raw() == INT32_MIN);
    FixedPoint<> v = -1.0;
    v /= 3u;
    REQUIRE(v.raw() == -1365);
    v = 1.0;
    v /= UINT32_MAX;
    REQUIRE(v.raw() == 0);
}

TEST_CASE("FixedPoint integer() over the whole range") {
    REQUIRE(FixedPoint<>(INT32_MIN, FixedPoint<>::RAW).integer() == -524288);
    REQUIRE(FixedPoint<>(INT32_MIN, FixedPoint<>::RAW).integer<int64_t>() == -524288);
    REQUIRE(FixedPoint<>(INT32_MAX, FixedPoint<>::RAW).integer() == 524288);
    REQUIRE(FixedPoint<>(-6144, FixedPoint<>::RAW).integer() == -2);
    REQUIRE(FixedPoint<>(-6143, FixedPoint<>::RAW).integer() == -1);
    REQUIRE(FixedPoint<>(-1.25).integer<4>() == -5);
    REQUIRE(FixedPoint<>(1.375).integer<4>() == 6);
    using U = FixedPoint<12, uint32_t>;
    REQUIRE(U(UINT32_MAX, U::RAW).integer() == 1048576u);
    REQUIRE(U(UINT32_MAX, U::RAW).integer<uint32_t>() == 1048576u);
    REQUIRE(U(6143, U::RAW).integer() == 1u);
    REQUIRE(U(6144, U::RAW).integer() == 2u);
    using One = FixedPoint<31>;
    REQUIRE(One(INT32_MIN, One::RAW).integer() == -1);
}

TEST_CASE("FixedPoint divided by a 64-bit unsigned number") {
    FixedPoint<> v = -3.0;
    REQUIRE((v / uint64_t(3)).raw() == -4096);
    REQUIRE((v / (uint64_t(1) << 32)).raw() == 0);
    v /= uint64_t(2);
    REQUIRE(v.raw() == -6144);
}

TEST_CASE("FixedPoint division at the most negative value") {
    static_assert((FixedPoint<>(INT32_MIN, FixedPoint<>::RAW) / FixedPoint<>(2, 0)).raw() == -262144 * 4096);
    static_assert((FixedPoint<>(262144, 0) / FixedPoint<>(INT32_MIN, FixedPoint<>::RAW)).raw() == -2048);
    volatile int32_t lowest = INT32_MIN;
    const FixedPoint<> low(lowest, FixedPoint<>::RAW);  // -524288
    REQUIRE((low / FixedPoint<>(2, 0)).raw() == -262144 * 4096);
    REQUIRE((low / FixedPoint<>(-2, 0)).raw() == 262144 * 4096);
    REQUIRE((low / FixedPoint<>(1, 0)).raw() == INT32_MIN);
    REQUIRE((low / low).raw() == 4096);
    REQUIRE((FixedPoint<>(-262144, 0) / low).raw() == 2048);
    REQUIRE((FixedPoint<>(262144, 0) / low).raw() == -2048);
    FixedPoint<> v = low;
    v /= FixedPoint<>(4096, 0);
    REQUIRE(v.raw() == -128 * 4096);
}
