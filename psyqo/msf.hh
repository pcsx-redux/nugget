/*

MIT License

Copyright (c) 2022 PCSX-Redux authors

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

#include <compare>

namespace psyqo {

/**
 * @brief Converts a BCD byte to a number.
 *
 * @param b The BCD byte, 0x00 to 0x99. It is not checked.
 * @return The number, 0 to 99.
 */
constexpr uint8_t btoi(uint8_t b) { return ((b / 16) * 10) + (b % 16); }

/**
 * @brief Converts a number to a BCD byte.
 *
 * @param i The number, 0 to 99. It is not checked.
 * @return The BCD byte, 0x00 to 0x99.
 */
constexpr uint8_t itob(uint8_t i) { return ((i / 10) * 16) + (i % 10); }

/**
 * @brief A position on a disc, in minutes, seconds, and frames.
 *
 * @details There are 75 frames, which are sectors, in a second. The fields are
 * numbers and not BCD: `toBCD` and `fromBCD` convert from and to what the drive
 * uses.
 *
 * The conversions from and to an LBA count from 00:00:00. The first data sector
 * of a disc, LBA 0 of its filesystem, is at 00:02:00, so there are 150 frames
 * to add or subtract, which `CDRomDevice::readSectors` does by itself.
 */
struct MSF {
    MSF() : m(0), s(0), f(0) {}
    MSF(uint8_t m, uint8_t s, uint8_t f) : m(m), s(s), f(f) {}

    /**
     * @brief Converts a number of frames from 00:00:00 to a position.
     */
    explicit MSF(uint32_t lba);
    std::strong_ordering operator<=>(const MSF &other) const;
    bool operator==(const MSF &other) const { return m == other.m && s == other.s && f == other.f; }

    /**
     * @brief Moves to the next frame, with the carries to seconds and minutes.
     */
    MSF &operator++();
    MSF operator++(int) {
        MSF tmp = *this;
        ++(*this);
        return tmp;
    }

    /**
     * @brief The number of frames from 00:00:00 to this position.
     */
    constexpr uint32_t toLBA() const { return (m * 60 + s) * 75 + f; }

    /**
     * @brief Writes the position as BCD.
     *
     * @param dst Receives 3 bytes: minutes, seconds, frames.
     */
    constexpr void toBCD(uint8_t *dst) const {
        dst[0] = itob(m);
        dst[1] = itob(s);
        dst[2] = itob(f);
    }

    /**
     * @brief Reads the position from BCD.
     *
     * @param src 3 bytes: minutes, seconds, frames.
     */
    constexpr void fromBCD(const uint8_t *src) {
        m = btoi(src[0]);
        s = btoi(src[1]);
        f = btoi(src[2]);
    }

    /**
     * @brief Sets the position to 00:00:00.
     */
    void reset() { m = s = f = 0; }
    union {
        struct {
            uint8_t m;  ///< Minutes.
            uint8_t s;  ///< Seconds, 0 to 59.
            uint8_t f;  ///< Frames, 0 to 74.
            uint8_t pad;
        };
        uint8_t data[4];
        uint32_t full;  ///< The three fields and `pad`, which the constructors leave as it is.
    };
};

}  // namespace psyqo
