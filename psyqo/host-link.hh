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

#pragma once

#include <stdint.h>

namespace psyqo {

/**
 * @brief The byte stream between the console and a host computer.
 *
 * @details One driver at a time owns the wire. The monitor (see
 * `psyqo/monitor.hh`) is a client of this layer. An application that does
 * not install the monitor can use the installed driver for its own traffic,
 * but only after `Kernel::takeOverKernel`: a resident debug monitor looks at
 * the port at every interrupt, takes the bytes it finds there, and stops the
 * program if one of them is zero.
 */
namespace HostLink {

/**
 * @brief The functions a link driver provides.
 *
 * @details They are called from the main thread as well as from the exception
 * handler, and do not use interrupts. The members up to and including
 * `rxClose` can't be null. Members that get added after it can be: a driver
 * that does not know about them leaves them out, and psyqo does without.
 *
 * Nothing reports yet that received bytes were lost.
 */
struct Driver {
    /**
     * @brief Gets the port ready to send and receive. Called once, by `install`.
     */
    void (*init)();

    /**
     * @brief Returns true if a received byte is waiting. Never blocks.
     */
    bool (*hasData)();

    /**
     * @brief Returns the next received byte, waiting for it if there is none.
     */
    uint8_t (*get)();

    /**
     * @brief Returns true if `put` would not wait. Never blocks.
     */
    bool (*hasRoom)();

    /**
     * @brief Sends a byte, waiting for as long as the link does not take it.
     */
    void (*put)(uint8_t);

    /**
     * @brief Tells the host that it can send.
     *
     * @details To call before a series of `get`. A link whose hardware holds
     * the host back by itself does nothing here.
     */
    void (*rxOpen)();

    /**
     * @brief Tells the host to stop sending, and clears receive errors.
     *
     * @details A few bytes may still arrive after this call.
     */
    void (*rxClose)();
};

/**
 * @brief Initializes a driver, and makes it the one in use.
 *
 * @details This is for custom drivers. The drivers psyqo comes with have a
 * function each, such as `installSIO1Driver`.
 *
 * @param driver The driver to use. It is not copied, and has to stay valid.
 */
void install(const Driver* driver);

/**
 * @brief Returns the driver in use, or null if there is none.
 */
const Driver* get();

}  // namespace HostLink

/**
 * @brief Uses the serial port, SIO1, as the link to the host.
 *
 * @details A port that is already transmitting keeps its rate and its
 * settings, so a program that was started through a debug monitor which
 * raised the rate stays in touch with its host. A port that is off is set to
 * 115200 bauds, 8 bits, no parity, 1 stop bit.
 *
 * This function should be called from `main`, before handing over control to
 * the application. As usual, its cost will only be added to the binary if it
 * is called.
 */
void installSIO1Driver();

/**
 * @brief Where an FT232H, or something that works like it, is on a board.
 *
 * @details The chip is two byte registers on the parallel port, one for the
 * data and one for its status. There is no way to detect them, so the program
 * has to know which board it is for. `FT232HBoards` has the known ones.
 */
struct FT232HBoard {
    uint32_t data;    ///< Address of the data register, in KSEG1.
    uint32_t status;  ///< Address of the status register, in KSEG1.
    /**
     * @brief The value for the delay and size register of the expansion region
     * 1, or zero to leave it as it is.
     */
    uint32_t exp1Config = 0;
    bool activeLow = false;  ///< The two status bits are 0 for ready.
};

/**
 * @brief The boards that monitor/hosts/ft232h-boards.mk describes.
 */
namespace FT232HBoards {
constexpr FT232HBoard c_psx232hA20 = {0xbf000000, 0xbf100000, (23 << 16) | 0x2422};
constexpr FT232HBoard c_psx232hA0 = {0xbf060004, 0xbf060005};
constexpr FT232HBoard c_picoDevUSB = {0xbf000000, 0xbf000001, (23 << 16) | 0x84};
constexpr FT232HBoard c_picoDevUART = {0xbf000002, 0xbf000003, (23 << 16) | 0x84};
constexpr FT232HBoard c_pioDevLite = {0xbf200000, 0xbf200001, (22 << 16) | 0x243f};
constexpr FT232HBoard c_orion = {0xbf020000, 0xbf060000, (23 << 16) | 0x921, true};
constexpr FT232HBoard c_powerReplay = {0xbf060008, 0xbf060009, (19 << 16) | 0x2830};
}  // namespace FT232HBoards

/**
 * @brief Uses an FT232H on the parallel port as the link to the host.
 *
 * @details This is for a chip set to its CPU-style FIFO mode, which the host
 * sees as a serial port. As with `installSIO1Driver`, this function should be
 * called from `main`, and its cost will only be added to the binary if it is
 * called.
 *
 * @param board The board, such as `FT232HBoards::c_powerReplay`. It is copied.
 */
void installFT232HDriver(const FT232HBoard& board);

}  // namespace psyqo
