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

}  // namespace psyqo
