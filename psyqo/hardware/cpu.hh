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

#include "psyqo/hardware/hwregs.hh"

namespace psyqo::Hardware::CPU {

/**
 * @brief The interrupt sources, as bits of `IReg` and `IMask`.
 */
enum class IRQ : uint32_t {
    VBlank = 1 << 0,
    GPU = 1 << 1,
    CDRom = 1 << 2,
    DMA = 1 << 3,
    Timer0 = 1 << 4,
    Timer1 = 1 << 5,
    Timer2 = 1 << 6,
    Controller = 1 << 7,
    SIO = 1 << 8,
    SPU = 1 << 9,
    PIO = 1 << 10,
};

/**
 * @brief One of the two interrupt registers, with a bit for each source.
 */
template <uint32_t offset>
struct IRQReg : public Register<offset> {
    using Register<offset>::operator=;
    // The one from Register would be hidden by the implicit one.
    uint32_t operator=(const IRQReg& other) const { return *this = uint32_t(other); }

    /**
     * @brief Enables the interrupt of a source, on `IMask`. Not for
     * `IReg`: a program can't raise an interrupt there.
     */
    void set(IRQ irq) { *this |= (static_cast<uint32_t>(irq)); }
    /**
     * @brief Clears the bit of a source.
     *
     * @details On `IReg`, this acknowledges the interrupt, and on `IMask`, this
     * disables it. On I_STAT, writing 0 acks a bit and writing 1 leaves it
     * alone, so clearing is a plain write: a read-modify-write would also ack
     * any bit raised between its read and its write. On I_MASK it stays a
     * read-modify-write.
     */
    void clear(IRQ irq) {
        if constexpr (offset == 0x0070) {
            Register<offset>::access() = ~static_cast<uint32_t>(irq);
        } else {
            *this &= ~(static_cast<uint32_t>(irq));
        }
    }

    /**
     * @brief Clears all of the bits.
     */
    void clear() { Register<offset>::access() = 0; }

    /**
     * @brief Whether the bit of a source is set.
     */
    bool isSet(IRQ irq) const { return (*this & static_cast<uint32_t>(irq)) != 0; }
};

/**
 * @brief I_STAT: the interrupts which are pending.
 */
extern IRQReg<0x0070> IReg;

/**
 * @brief I_MASK: the interrupts which are enabled.
 */
extern IRQReg<0x0074> IMask;

/**
 * @brief The enable bits and the priorities of the DMA channels.
 */
extern Register<0x00f0> DPCR;

/**
 * @brief The DMA interrupt settings and flags.
 */
extern Register<0x00f4> DICR;

extern Register<0x0000, uint32_t, WriteQueue::Bypass> WriteQueueFlusher;

/**
 * @brief Waits until the writes to hardware registers have reached them.
 *
 * @details This is a read which bypasses the write queue.
 */
static inline void flushWriteQueue() { WriteQueueFlusher.throwAway(); }

}  // namespace psyqo::Hardware::CPU
