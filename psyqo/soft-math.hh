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

#include <stdint.h>

#include <concepts>

#include "fixed-point.hh"
#include "psyqo/matrix.hh"
#include "psyqo/trigonometry.hh"
#include "psyqo/vector.hh"

namespace psyqo {

/**
 * @brief Vector and matrix operations on the CPU.
 *
 * @details Except for `squareRoot` of an integer, none of this uses the GTE.
 * `GteMath` has faster versions of some of these, which change registers of the
 * GTE. Nothing checks for overflow.
 */
namespace SoftMath {

/**
 * @brief The axis of a rotation.
 */
enum class Axis { X, Y, Z };
/**
 * @brief Generate a rotation matrix for a given angle and axis.
 * @details With s and c the sine and the cosine of the angle, the rows are:
 * - around X: (1, 0, 0), (0, c, s), (0, -s, c)
 * - around Y: (c, 0, -s), (0, 1, 0), (s, 0, c)
 * - around Z: (c, s, 0), (-s, c, 0), (0, 0, 1)
 * @param m The matrix to store the result in.
 * @param t The angle to rotate by.
 * @param a The axis to rotate around.
 * @param trig A trigonometry object to use for sine and cosine calculations.
 */
void generateRotationMatrix33(Matrix33 *m, Angle t, Axis a, const Trig<> &trig);
[[deprecated("Use the reference version instead")]] static inline void generateRotationMatrix33(Matrix33 *m, Angle t,
                                                                                                Axis a,
                                                                                                const Trig<> *trig) {
    generateRotationMatrix33(m, t, a, *trig);
}

/**
 * @brief Generate a rotation matrix for a given angle and axis.
 * @param t The angle to rotate by.
 * @param a The axis to rotate around.
 * @param trig A trigonometry object to use for sine and cosine calculations.
 * @return Matrix33 The rotation matrix.
 */
[[nodiscard]] Matrix33 generateRotationMatrix33(Angle t, Axis a, const Trig<> &trig);
[[nodiscard]] [[deprecated("Use the reference version instead")]] static inline Matrix33 generateRotationMatrix33(
    Angle t, Axis a, const Trig<> *trig) {
    return generateRotationMatrix33(t, a, *trig);
}

/**
 * @brief Multiply two 3x3 matrices.
 *
 * @details The result is m2 * m1. Applied to a vector, it does what `m1` does,
 * then what `m2` does.
 *
 * @param m1 The first matrix.
 * @param m2 The second matrix.
 * @param out The matrix to store the result in. May be the same as m1 or m2.
 */
void multiplyMatrix33(const Matrix33 &m1, const Matrix33 &m2, Matrix33 *out);
[[deprecated("Use the reference version instead")]] static inline void multiplyMatrix33(const Matrix33 *m1,
                                                                                        const Matrix33 *m2,
                                                                                        Matrix33 *out) {
    multiplyMatrix33(*m1, *m2, out);
}

/**
 * @brief Multiply two 3x3 matrices.
 *
 * @details The result is m2 * m1. Applied to a vector, it does what `m1` does,
 * then what `m2` does.
 *
 * @param m1 The first matrix.
 * @param m2 The second matrix.
 * @return Matrix33 The result of the multiplication.
 */
[[nodiscard]] Matrix33 multiplyMatrix33(const Matrix33 &m1, const Matrix33 &m2);
[[nodiscard]] [[deprecated("Use the reference version instead")]] static inline Matrix33 multiplyMatrix33(
    const Matrix33 *m1, const Matrix33 *m2) {
    return multiplyMatrix33(*m1, *m2);
}

/**
 * @brief Scale a 3x3 matrix by a scalar, in place.
 *
 * @param m The matrix to scale.
 * @param s The scalar to scale by.
 */
void scaleMatrix33(Matrix33 *m, FixedPoint<> s);

/**
 * @brief Multiply a 3x3 matrix by a 3D vector.
 *
 * @param m The matrix.
 * @param v The vector.
 * @param out The vector to store the result in. May be the same as v.
 */
void matrixVecMul3(const Matrix33 &m, const Vec3 &v, Vec3 *out);
[[deprecated("Use the reference version instead")]] static inline void matrixVecMul3(const Matrix33 *m, const Vec3 *v,
                                                                                     Vec3 *out) {
    matrixVecMul3(*m, *v, out);
}

/**
 * @brief Multiply a 3x3 matrix by a 3D vector, returning only the x and y components.
 *
 * @param m The matrix.
 * @param v The vector.
 * @param out The vector to store the result in.
 */
void matrixVecMul3xy(const Matrix33 &m, const Vec3 &v, Vec2 *out);
[[deprecated("Use the reference version instead")]] static inline void matrixVecMul3xy(const Matrix33 *m, const Vec3 *v,
                                                                                       Vec2 *out) {
    matrixVecMul3xy(*m, *v, out);
}

/**
 * @brief Multiply a 3x3 matrix by a 3D vector, returning only the z component.
 *
 * @param m The matrix.
 * @param v The vector.
 * @return FixedPoint<> The z component of the result.
 */
[[nodiscard]] FixedPoint<> matrixVecMul3z(const Matrix33 &m, const Vec3 &v);
[[nodiscard]] [[deprecated("Use the reference version instead")]] static inline FixedPoint<> matrixVecMul3z(
    const Matrix33 *m, const Vec3 *v) {
    return matrixVecMul3z(*m, *v);
}

/**
 * @brief Compute the cross product of two 3D vectors.
 *
 * @param v1 The first vector.
 * @param v2 The second vector.
 * @param out The vector to store the result in. May be the same as v1 or v2.
 */
void crossProductVec3(const Vec3 &v1, const Vec3 &v2, Vec3 *out);
[[deprecated("Use the reference version instead")]] static inline void crossProductVec3(const Vec3 *v1, const Vec3 *v2,
                                                                                        Vec3 *out) {
    crossProductVec3(*v1, *v2, out);
}

/**
 * @brief Compute the cross product of two 3D vectors.
 *
 * @param v1 The first vector.
 * @param v2 The second vector.
 * @return Vec3 The cross product.
 */
[[nodiscard]] Vec3 crossProductVec3(const Vec3 &v1, const Vec3 &v2);
[[nodiscard]] [[deprecated("Use the reference version instead")]] static inline Vec3 crossProductVec3(const Vec3 *v1,
                                                                                                      const Vec3 *v2) {
    return crossProductVec3(*v1, *v2);
}

/**
 * @brief Compute the determinant of a 3x3 matrix.
 *
 * @param m The matrix.
 * @return FixedPoint<> The determinant.
 */
[[nodiscard]] FixedPoint<> matrixDeterminant3(const Matrix33 &m);
[[nodiscard]] [[deprecated("Use the reference version instead")]] static inline FixedPoint<> matrixDeterminant3(
    const Matrix33 *m) {
    return matrixDeterminant3(*m);
}

/** @brief floor(sqrt(x)), the implementation behind squareRoot(U). */
[[nodiscard]] uint32_t integerSquareRoot(uint32_t x);

/**
 * @brief Computes the integer square root of an unsigned 32-bit integer.
 *
 * @details Returns floor(sqrt(x)) for every 32-bit input, with no loops and no
 * divisions. It uses the GTE's LZCS/LZCR leading-zero counter, so the GTE must
 * be enabled (SR bit 30) when this is called. Application::run() enables it:
 * its critical-section writes to SR (Kernel::fastEnterCriticalSection and
 * fastLeaveCriticalSection) both set bit 30. Code that runs before that, such
 * as static constructors, sees whatever SR the BIOS left.
 *
 * Only unsigned arguments pick this overload: squareRoot(49) is the fixed
 * point root of 49.0, squareRoot(49u) is the integer 7.
 *
 * @param x The number to compute the square root of.
 * @return The floor of the square root of x.
 */
template <std::unsigned_integral U>
    requires(sizeof(U) <= sizeof(uint32_t))
[[nodiscard]] U squareRoot(U x) {
    return static_cast<U>(integerSquareRoot(x));
}

/** @brief Computes the square root of a fixed point number, given an approximative hint.
 *
 * @param x The number to compute the square root of.
 * @param y The approximative hint of the result. Unused: the root is computed
 * without one, to within 0.51 of a raw unit. A raw x of 1 or less returns 0.
 * @return psyqo::FixedPoint<> The square root.
 */
[[nodiscard]] FixedPoint<> squareRoot(FixedPoint<> x, FixedPoint<> y);

/**
 * @brief Computes the square root of a fixed point number.
 *
 * @param x The number to compute the square root of.
 * @return psyqo::FixedPoint<> The square root.
 */
[[nodiscard]] static inline FixedPoint<> squareRoot(FixedPoint<> x) { return squareRoot(x, x / 2); }

/**
 * @brief Computes the inverse square root of a fixed point number, given an
 * approximative hint.
 *
 * @details This does four steps of Newton's method, and does not test whether
 * they converged. For `x` below 1.0, a hint too far from the result gives a wrong
 * one. From 1.0 up, a bad hint gets replaced.
 *
 * @param x The number to compute the inverse square root of.
 * @param y The approximative hint of the result.
 * @return psyqo::FixedPoint<> The inverse square root.
 */
[[nodiscard]] FixedPoint<> inverseSquareRoot(FixedPoint<> x, FixedPoint<> y);

/**
 * @brief Computes the inverse square root of a fixed point number.
 *
 * @param x The number to compute the inverse square root of.
 * @return psyqo::FixedPoint<> The inverse square root, or 0 if x is not positive.
 */
[[nodiscard]] FixedPoint<> inverseSquareRoot(FixedPoint<> x);

/**
 * @brief Computes the norm of a 3D vector.
 *
 * @param v The vector.
 * @return psyqo::FixedPoint<> The norm.
 */
[[nodiscard]] FixedPoint<> normOfVec3(const Vec3 &v);
[[nodiscard]] [[deprecated("Use the reference version instead")]] static inline FixedPoint<> normOfVec3(const Vec3 *v) {
    return normOfVec3(*v);
}

/**
 * @brief Normalizes a 3D vector, in place.
 *
 * @details A vector whose length rounds to 0 is left as it is.
 *
 * @param v The vector to normalize.
 */
void normalizeVec3(Vec3 *v);

/**
 * @brief Normalizes a 3D vector in place, using a faster but less accurate
 * algorithm.
 *
 * @details A vector whose squared length rounds to 0 is left as it is.
 *
 * @param v The vector to normalize.
 */
void fastNormalizeVec3(Vec3 *v);

/**
 * @brief Projects a 3D point onto a 2D plane.
 *
 * @details The result is (x * h / z, y * h / z).
 *
 * @param v The vector to project. Its z must not be 0, which is not checked.
 * @param h The distance from the origin to the plane.
 * @param out The vector to store the result in.
 */
void project(const Vec3 *v, FixedPoint<> h, Vec2 *out);

}  // namespace SoftMath

}  // namespace psyqo
