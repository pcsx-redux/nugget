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

namespace psyqo::Hardware {

/**
 * @brief Whether accesses to a register go through the write queue of the CPU.
 *
 * @details `Use` is for the addresses from 0x1f801000, and `Bypass` for the
 * same registers seen from 0xbf801000.
 */
enum class WriteQueue {
    Use = true,
    Bypass = false,
};

template <uint32_t offset, uint32_t BaseAddress, typename T>
struct BasicAccess {
    // The index counts registers of type T, not bytes.
    static volatile T& access(int index = 0) { return *accessPtr(index); }
    static volatile T* accessPtr(int index = 0) { return reinterpret_cast<volatile T*>(BaseAddress + offset) + index; }
};

template <uint32_t offset, typename T = uint32_t, WriteQueue writeQueue = WriteQueue::Use,
          typename Access = BasicAccess<offset, writeQueue == WriteQueue::Use ? 0x1f801000 : 0xbf801000, T>>

/**
 * @brief A hardware register, used like a variable.
 *
 * @details Reading the object reads the register, and assigning to it writes
 * it. Each operator does one read, one write, or a read then a write, so an
 * interrupt can come in between for those like `|=`.
 *
 * @tparam offset The offset of the register from 0x1f801000, in bytes.
 * @tparam T The type of the register, which is the size of the accesses.
 * @tparam writeQueue Whether to go through the write queue of the CPU.
 * @tparam Access How to get at the register, for those which need more than an
 * address.
 */
struct Register {
    static constexpr uint32_t BaseAddress = writeQueue == WriteQueue::Use ? 0x1f801000 : 0xbf801000;
    constexpr Register() = default;
    // A copy would not read the register. To keep its value, name the type:
    // `uint32_t saved = DPCR;`
    Register(const Register&) = delete;

    /**
     * @brief Reads the register and drops the value, for those where a read has
     * an effect.
     */
    void throwAway() const { *Access::accessPtr(); }
    operator T() const { return access(); }
    T operator=(T value) const {
        access() = value;
        return value;
    }
    // `DICR = DICR` reads the register and writes the value back.
    T operator=(const Register& other) const { return *this = T(other); }
    T operator|=(T value) const {
        T tmp = access();
        tmp |= value;
        access() = tmp;
        return tmp;
    }
    T operator&=(T value) const {
        T tmp = access();
        tmp &= value;
        access() = tmp;
        return tmp;
    }
    T operator^=(T value) const {
        T tmp = access();
        tmp ^= value;
        access() = tmp;
        return tmp;
    }
    T operator++() const {
        T tmp = access();
        tmp++;
        access() = tmp;
        return tmp;
    }
    T operator++(int) const {
        T tmp = access();
        T ret = tmp;
        tmp++;
        access() = tmp;
        return ret;
    }
    T operator--() const {
        T tmp = access();
        tmp--;
        access() = tmp;
        return tmp;
    }
    T operator--(int) const {
        T tmp = access();
        T ret = tmp;
        tmp--;
        access() = tmp;
        return ret;
    }
    T operator+=(T value) const {
        T tmp = access();
        tmp += value;
        access() = tmp;
        return tmp;
    }
    T operator-=(T value) const {
        T tmp = access();
        tmp -= value;
        access() = tmp;
        return tmp;
    }
    T operator*=(T value) const {
        T tmp = access();
        tmp *= value;
        access() = tmp;
        return tmp;
    }
    T operator/=(T value) const {
        T tmp = access();
        tmp /= value;
        access() = tmp;
        return tmp;
    }
    T operator%=(T value) const {
        T tmp = access();
        tmp %= value;
        access() = tmp;
        return tmp;
    }
    T operator<<=(T value) const {
        T tmp = access();
        tmp <<= value;
        access() = tmp;
        return tmp;
    }
    T operator>>=(T value) const {
        T tmp = access();
        tmp >>= value;
        access() = tmp;
        return tmp;
    }
    T operator+(T value) const { return access() + value; }
    T operator-(T value) const { return access() - value; }
    T operator*(T value) const { return access() * value; }
    T operator/(T value) const { return access() / value; }
    T operator%(T value) const { return access() % value; }
    T operator<<(T value) const { return access() << value; }
    T operator>>(T value) const { return access() >> value; }
    T operator&(T value) const { return access() & value; }
    T operator|(T value) const { return access() | value; }
    T operator^(T value) const { return access() ^ value; }
    T operator~() const { return ~access(); }
    T operator!() const { return !access(); }
    T operator&&(T value) const { return access() && value; }
    T operator||(T value) const { return access() || value; }
    bool operator==(T value) const { return access() == value; }
    bool operator!=(T value) const { return access() != value; }
    bool operator<(T value) const { return access() < value; }
    bool operator>(T value) const { return access() > value; }
    bool operator<=(T value) const { return access() <= value; }
    bool operator>=(T value) const { return access() >= value; }
    T operator[](int index) const { return access(index); }

    /**
     * @brief The register as a volatile reference.
     *
     * @param index For a group of registers of this type in a row, which one,
     * counted in elements and not in bytes. The operator `[]` reads one of
     * them.
     */
    volatile T& access(int index = 0) const { return Access::access(index); }
};

}  // namespace psyqo::Hardware
