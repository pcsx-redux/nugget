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

#include <EASTL/functional.h>
#include <stdint.h>

#include <compare>
#include <concepts>
#include <type_traits>

namespace psyqo {

namespace FixedPointInternals {

// Never defined: see the constructor from floating point below.
void theNumberDoesNotFitInThisFixedPointType();

void printInt(uint32_t value, const eastl::function<void(char)>&, unsigned scale);

constexpr uint32_t iDiv(uint64_t rem, uint32_t base, unsigned scale) {
    rem *= scale;
    uint64_t b = base;
    uint64_t res, d = 1;
    uint32_t high = rem >> 32;

    res = 0;
    if (high >= base) {
        high /= base;
        res = static_cast<uint64_t>(high) << 32;
        rem -= static_cast<uint64_t>(high * base) << 32;
    }

    while (static_cast<int64_t>(b) > 0 && b < rem) {
        b = b + b;
        d = d + d;
    }

    do {
        if (rem >= b) {
            rem -= b;
            res += d;
        }
        b >>= 1;
        d >>= 1;
    } while (d);

    return res;
}

constexpr int32_t dDiv(int32_t a, int32_t b, unsigned scale) {
    // The magnitudes are unsigned, as the one of INT32_MIN does not fit an int32_t.
    uint32_t ua = a;
    uint32_t ub = b;
    int s = 1;
    if (a < 0) {
        ua = 0u - ua;
        s = -1;
    }
    if (b < 0) {
        ub = 0u - ub;
        s = -s;
    }
    return iDiv(ua, ub, scale) * s;
}

}  // namespace FixedPointInternals

/**
 * @brief Fixed point number type.
 *
 * @details This is a fixed point number type with a configurable number
 * of fractional bits. The default is 12 fractional bits, which is
 * suitable for representing 3D coordinates in the PSX's 20.12 fixed
 * point format. The number of fractional bits can be changed by
 * specifying a different value for the template parameter
 * `precisionBits`. The underlying integer type can also be changed
 * by specifying a different type for the template parameter `T`.
 * The default is `int32_t`, but `int16_t`, `int8_t`, `uint32_t`,
 * `uint16_t`, and `uint8_t` are also supported. The template
 * behaves as a value type, and supports most of the usual arithmetic
 * operators. Its size is the same as the underlying integer type.
 *
 * An integer operand counts as a whole number: `x + 1` adds 1.0. Products and
 * quotients of two fixed point numbers go through a wider intermediate value,
 * and are rounded toward zero. Nothing checks for overflow, nor for a division
 * by zero. The CPU has no 64-bit division, so dividing two 32-bit fixed point
 * numbers runs a loop in software.
 *
 * @tparam precisionBits The number of fractional bits to use.
 * @tparam T The underlying integer type to use.
 * @tparam Scale The scale of the fixed point number. The default is
 * 2 raised to the power of `precisionBits`, but this can be changed
 * to produce fixed point numbers with a different range. A scale
 * which is not a power of 2 will produce slower codegen. This is
 * used for the external representation of the fixed point number.
 */
template <unsigned precisionBits = 12, std::integral T = int32_t, unsigned Scale = (1u << precisionBits)>
    requires((precisionBits > 0) && (precisionBits < 32) && ((sizeof(T) == 4) || (sizeof(T) == 2) || sizeof(T) == 1))
class FixedPoint {
    using signedUpType = std::conditional<sizeof(T) == 4, int64_t, int32_t>::type;
    using unsignedUpType = std::conditional<sizeof(T) == 4, uint64_t, uint32_t>::type;
    using upType = std::conditional<std::is_signed<T>::value, signedUpType, unsignedUpType>::type;

    // The raw value divided by a positive number, rounded to nearest, halves away
    // from zero. The magnitude is divided as unsigned, so that nothing wraps, and
    // so that a power of two is only a shift.
    [[gnu::always_inline]] constexpr auto roundedDivide(uint32_t divisor, uint32_t half) const {
        if constexpr (std::is_signed<T>::value) {
            if (value < 0) return int32_t(0u - ((0u - uint32_t(value)) + half) / divisor);
            return int32_t((uint32_t(value) + half) / divisor);
        } else {
            return uint32_t(value) / divisor + ((uint32_t(value) % divisor) >= (divisor - half));
        }
    }

  public:
    /**
     * @brief The raw value of the fixed point number.
     *
     * @details This is the raw value of the fixed point number, and
     * can be used to access the underlying integer type directly, which
     * can be useful for some operations.
     */
    T value;

    /**
     * @brief The raw value of the fixed point number, same as the field
     * `value`.
     */
    constexpr T raw() const { return value; }

    /**
     * @brief The scale of the fixed point number.
     *
     */
    static constexpr unsigned scale = Scale;

    /**
     * @brief Constructs a fixed point number from an integer and a
     * fraction.
     *
     * @param integer The integer part.
     * @param fraction The fraction, in units of 1 / `scale`. It is added to
     * the integer part, also when that one is negative.
     */
    explicit constexpr FixedPoint(T integer, T fraction) : value(integer * scale + fraction) {
        static_assert(sizeof(FixedPoint) == sizeof(T));
    }

    /**
     * @brief Constructs a fixed point number from a floating point
     * number.
     *
     * @details Note that this is a `consteval` function, so it can
     * only be used with compile-time constants. This is intentional,
     * as the conversion from floating point to fixed point is
     * basically impossible to do at runtime without using floating
     * point arithmetic, which is not available on the PSX.
     */
    consteval FixedPoint(long double ld) {
        bool negative = ld < 0;
        long double scaled = ld * scale + (negative ? -0.5 : 0.5);
        int64_t rounded = int64_t(scaled);
        // This one is not constexpr, so the compiler stops here with its name.
        if (int64_t(T(rounded)) != rounded) {
            FixedPointInternals::theNumberDoesNotFitInThisFixedPointType();
        }
        value = T(rounded);
    }

    /**
     * @brief Constructs zero.
     */
    constexpr FixedPoint() : value(0) {}
    constexpr FixedPoint(const FixedPoint&) = default;
    constexpr FixedPoint(FixedPoint&&) = default;
    constexpr FixedPoint& operator=(const FixedPoint&) = default;

    enum Raw { RAW };

    /**
     * @brief Constructs a fixed point number from its raw value.
     *
     * @param raw The raw value. For example, `FixedPoint<>(2048,
     * FixedPoint<>::RAW)` is 0.5.
     */
    constexpr FixedPoint(T raw, Raw) : value(raw) {}

    /**
     * @brief Construct a new Fixed Point number from a different
     * fixed point number.
     *
     * @details When there are fewer fractional bits, the extra ones are
     * dropped, which rounds down. The result is not checked to fit in `T`.
     */
    template <unsigned otherPrecisionBits = 12, std::integral U = int32_t>
    explicit constexpr FixedPoint(FixedPoint<otherPrecisionBits, U> other) {
        if constexpr (precisionBits == otherPrecisionBits) {
            value = T(other.value);
        } else if constexpr (precisionBits > otherPrecisionBits) {
            value = T(other.value << (precisionBits - otherPrecisionBits));
        } else if constexpr (precisionBits < otherPrecisionBits) {
            value = T(other.value >> (otherPrecisionBits - precisionBits));
        }
    }

    /**
     * @brief Returns the integer part of the fixed point number.
     *
     * @details This returns the integer part of the fixed point,
     * rounded to the nearest integer. Note that this is not the same
     * as truncating the fixed point number, as it rounds to the
     * nearest integer, rather than towards zero.
     *
     * @tparam factor The factor to scale the integer part by. This
     * defaults to 1, which means that the integer part is returned
     * as-is. It can be used to return the integer part scaled by
     * some factor, which can be useful for some operations.
     * The codegen for this will be bad if the factor is not a
     * power of 2. `scale` has to be a multiple of it.
     * @return constexpr T The integer part of the fixed point number.
     */
    template <size_t factor = 1>
    constexpr T integer() const {
        return T(roundedDivide(scale / factor, scale / (2 * factor)));
    }

    /**
     * @brief Returns the integer part of the fixed point number, in another
     * type.
     *
     * @details The value is rounded to the nearest integer, then converted to
     * `U` without a check.
     *
     * @tparam U The type to return.
     */
    template <std::integral U>
    constexpr U integer() const {
        return U(roundedDivide(scale, scale / 2));
    }

    /**
     * @brief Returns the floor of the fixed point number.
     *
     * @details This returns the largest integer less than or equal
     * to the fixed point number. For example, floor of 3.7 is 3,
     * floor of -3.7 is -4.
     *
     * @tparam U The type to return the floor value in. Defaults to
     * the underlying type T.
     * @return constexpr U The floor value of the fixed point number.
     */
    template <std::integral U = T>
    constexpr U floor() const {
        // Divide the unsigned magnitude and put the sign back, before narrowing
        // to U. Nothing wraps this way, even next to the limits of T.
        if constexpr (std::is_signed<T>::value) {
            if (value < 0) {
                return U(int32_t(0u - ((0u - uint32_t(value)) + (scale - 1)) / scale));
            }
        }
        return U(uint32_t(value) / scale);
    }

    /**
     * @brief Returns the ceiling of the fixed point number.
     *
     * @details This returns the smallest integer greater than or
     * equal to the fixed point number. For example, ceil of 3.2
     * is 4, ceil of -3.2 is -3.
     *
     * @tparam U The type to return the ceiling value in. Defaults
     * to the underlying type T.
     * @return constexpr U The ceiling value of the fixed point number.
     */
    template <std::integral U = T>
    constexpr U ceil() const {
        if constexpr (std::is_signed<T>::value) {
            if (value < 0) {
                return U(int32_t(0u - (0u - uint32_t(value)) / scale));
            }
        }
        return U(uint32_t(value) / scale + ((uint32_t(value) % scale) != 0));
    }

    /**
     * @brief Prints out the fixed point number.
     *
     * @details This prints out the fixed point number using the provided
     * function for emitting characters out. Note that the formatting is
     * pretty basic for now, and only supports printing out the number in
     * decimal format, with no padding or precision setting. Maximum
     * displayed precision is 5 decimal places.
     *
     * @param charPrinter A function that prints a single character, to
     * be used to print the fixed point number.
     */
    void print(const eastl::function<void(char)>& charPrinter) const {
        T copy = value;
        if constexpr (std::is_signed<T>::value) {
            if (copy < 0) {
                charPrinter('-');
                copy = -copy;
            }
        }
        FixedPointInternals::printInt(copy, charPrinter, scale);
    }

    /**
     * @brief The absolute value.
     */
    constexpr FixedPoint abs() const {
        FixedPoint ret = *this;
        if constexpr (std::is_signed<T>::value) {
            if (ret.value < 0) {
                ret.value = -ret.value;
            }
        }
        return ret;
    }

    constexpr FixedPoint operator+(FixedPoint other) const {
        FixedPoint ret = *this;
        ret.value += other.value;
        return ret;
    }

    template <std::integral U>
    constexpr FixedPoint operator+(U other) const {
        FixedPoint ret = *this;
        ret.value += other * scale;
        return ret;
    }

    constexpr FixedPoint operator-(FixedPoint other) const {
        FixedPoint ret = *this;
        ret.value -= other.value;
        return ret;
    }

    template <std::integral U>
    constexpr FixedPoint operator-(U other) const {
        FixedPoint ret = *this;
        ret.value -= other * scale;
        return ret;
    }

    constexpr FixedPoint operator*(FixedPoint other) const {
        upType t = value;
        t *= other.value;
        t /= upType(scale);
        FixedPoint ret;
        ret.value = t;
        return ret;
    }

    template <std::integral U>
    constexpr FixedPoint operator*(U other) const {
        FixedPoint ret = *this;
        ret.value *= other;
        return ret;
    }

    constexpr FixedPoint operator/(FixedPoint other) const {
        FixedPoint ret;
        if constexpr (sizeof(T) == 4) {
            if constexpr (std::is_signed<T>::value) {
                ret.value = FixedPointInternals::dDiv(value, other.value, scale);
            } else if constexpr (!std::is_signed<T>::value) {
                ret.value = FixedPointInternals::iDiv(value, other.value, scale);
            }
        } else if constexpr (sizeof(T) < 4) {
            upType t = value;
            t *= upType(scale);
            t /= other.value;
            ret.value = t;
        }
        return ret;
    }

    template <std::integral U>
    constexpr FixedPoint operator/(U other) const {
        FixedPoint ret = *this;
        if constexpr (std::is_signed<T>::value && !std::is_signed<U>::value) {
            // A signed value divided by an unsigned one converts to unsigned
            // first, so divide the magnitude and put the sign back.
            if constexpr (sizeof(U) > 4) {
                if (other > 0xffffffffu) return FixedPoint(T(0), RAW);
                return *this / uint32_t(other);
            }
            ret.value = value < 0 ? T(0u - (0u - uint32_t(value)) / other) : T(uint32_t(value) / other);
        } else {
            ret.value /= other;
        }
        return ret;
    }

    constexpr FixedPoint operator-() const {
        FixedPoint ret = *this;
        ret.value = -ret.value;
        return ret;
    }

    constexpr FixedPoint& operator+=(FixedPoint other) {
        value += other.value;
        return *this;
    }

    template <std::integral U>
    constexpr FixedPoint& operator+=(U other) {
        value += other * scale;
        return *this;
    }

    constexpr FixedPoint& operator-=(FixedPoint other) {
        value -= other.value;
        return *this;
    }

    template <std::integral U>
    constexpr FixedPoint& operator-=(U other) {
        value -= other * scale;
        return *this;
    }

    constexpr FixedPoint& operator*=(FixedPoint other) {
        upType t = value;
        t *= other.value;
        t /= upType(scale);
        value = t;
        return *this;
    }

    template <std::integral U>
    constexpr FixedPoint& operator*=(U other) {
        value *= other;
        return *this;
    }

    constexpr FixedPoint& operator/=(FixedPoint other) {
        if constexpr (sizeof(T) == 4) {
            if constexpr (std::is_signed<T>::value) {
                value = FixedPointInternals::dDiv(value, other.value, scale);
            } else if constexpr (!std::is_signed<T>::value) {
                value = FixedPointInternals::iDiv(value, other.value, scale);
            }
        } else if constexpr (sizeof(T) < 4) {
            upType t = value;
            t *= upType(scale);
            t /= other.value;
            value = t;
        }
        return *this;
    }

    template <std::integral U>
    constexpr FixedPoint& operator/=(U other) {
        if constexpr (std::is_signed<T>::value && !std::is_signed<U>::value) {
            value = (*this / other).value;
        } else {
            value /= other;
        }
        return *this;
    }

    auto operator<=>(const FixedPoint& other) const = default;

    constexpr FixedPoint operator<<(unsigned shift) const {
        FixedPoint ret = *this;
        ret.value <<= shift;
        return ret;
    }

    constexpr FixedPoint operator>>(unsigned shift) const {
        FixedPoint ret = *this;
        ret.value >>= shift;
        return ret;
    }

    constexpr FixedPoint& operator<<=(unsigned shift) {
        value <<= shift;
        return *this;
    }

    constexpr FixedPoint& operator>>=(unsigned shift) {
        value >>= shift;
        return *this;
    }

    constexpr FixedPoint operator++() {
        value += scale;
        return *this;
    }

    constexpr FixedPoint operator++(int) {
        FixedPoint ret = *this;
        value += scale;
        return ret;
    }

    constexpr FixedPoint operator--() {
        value -= scale;
        return *this;
    }

    constexpr FixedPoint operator--(int) {
        FixedPoint ret = *this;
        value -= scale;
        return ret;
    }

    constexpr bool operator!() const { return value == 0; }
};

template <unsigned precisionBits = 12, std::integral T = int32_t, unsigned scale = 1u << precisionBits,
          std::integral U = int32_t>
constexpr FixedPoint<precisionBits, T, scale> operator+(U a, FixedPoint<precisionBits, T, scale> b) {
    return b + a;
}

template <unsigned precisionBits = 12, std::integral T = int32_t, unsigned scale = 1u << precisionBits,
          std::integral U = int32_t>
constexpr FixedPoint<precisionBits, T, scale> operator-(U a, FixedPoint<precisionBits, T, scale> b) {
    return -b + a;
}

template <unsigned precisionBits = 12, std::integral T = int32_t, unsigned scale = 1u << precisionBits,
          std::integral U = int32_t>
constexpr FixedPoint<precisionBits, T, scale> operator*(U a, FixedPoint<precisionBits, T, scale> b) {
    return b * a;
}

template <unsigned precisionBits = 12, std::integral T = int32_t, unsigned scale = 1u << precisionBits,
          std::integral U = int32_t>
constexpr FixedPoint<precisionBits, T, scale> operator/(U a, FixedPoint<precisionBits, T, scale> b) {
    FixedPoint<precisionBits, T, scale> ret;
    if constexpr (sizeof(T) == 4) {
        if constexpr (std::is_signed<T>::value || std::is_signed<U>::value) {
            ret.value = FixedPointInternals::dDiv(a * int32_t(scale), b.raw(), scale);
        } else {
            ret.value = FixedPointInternals::iDiv(a * uint32_t(scale), b.raw(), scale);
        }
    } else if constexpr (sizeof(T) <= 2) {
        // a / b in the external scale is a * scale * scale / b.raw(); the 16 and
        // 8 bit paths need the full width and the actual scale, not the default.
        ret.value = T(int64_t(a) * scale * scale / b.raw());
    }
    return ret;
}

namespace fixed_point_literals {

/**
 * @brief User-defined literal for constructing a 20.12 fixed point number.
 *
 * @param value The value to construct the fixed point number from.
 * @return consteval FixedPoint<> The constructed fixed point number.
 */
consteval FixedPoint<> operator""_fp(long double value) { return value; }

}  // namespace fixed_point_literals

}  // namespace psyqo
