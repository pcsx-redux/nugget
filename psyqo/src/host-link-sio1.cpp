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

#include "monitor/link-sio1.h"
#include "psyqo/host-link.hh"

namespace {

// The control register between two receives. A board that has to keep RTS up
// has it in there, see MONITOR_SIO1_RTS_ALWAYS in monitor/link-sio1.h.
uint16_t s_idle;

void init() {
    uint16_t ctrl = SIOS[1].ctrl;
    if (ctrl & SIO_CTRL_TXEN) {
        // Whoever set the port up may only have wanted to print.
        ctrl |= SIO_CTRL_RXE;
        SIOS[1].ctrl = ctrl;
    } else {
        linkInit();
        ctrl = SIO1_CTRL_IDLE;
    }
    s_idle = ctrl;
}

constexpr psyqo::HostLink::Driver c_driver = {
    .init = init,
    .hasData = []() { return (SIOS[1].stat & SIO_STAT_RXRDY) != 0; },
    .get = linkGetByte,
    .hasRoom = []() { return linkTxReady() != 0; },
    .put = linkPutByte,
    .rxOpen = []() { SIOS[1].ctrl = s_idle | SIO_CTRL_RTS; },
    .rxClose = []() { SIOS[1].ctrl = s_idle | SIO_CTRL_ERRRES; },
};

}  // namespace

void psyqo::installSIO1Driver() { HostLink::install(&c_driver); }
