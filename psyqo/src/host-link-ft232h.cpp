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

#include <stdint.h>

#include "psyqo/host-link.hh"

namespace {

// Status bits, see monitor/link-ft232h.h: bytes to read, and room to send.
constexpr uint8_t c_rxf = 0x01;
constexpr uint8_t c_txe = 0x02;

psyqo::FT232HBoard s_board;

volatile uint8_t& data() { return *reinterpret_cast<volatile uint8_t*>(s_board.data); }

bool isReady(uint8_t bit) {
    const uint8_t status = *reinterpret_cast<volatile uint8_t*>(s_board.status);
    return ((status & bit) != 0) != s_board.activeLow;
}

constexpr psyqo::HostLink::Driver c_driver = {
    .init =
        []() {
            if (s_board.exp1Config == 0) return;
            *reinterpret_cast<volatile uint32_t*>(0xbf801008) = s_board.exp1Config;
        },
    .hasData = []() { return isReady(c_rxf); },
    .get = []() -> uint8_t {
        while (!isReady(c_rxf));
        return data();
    },
    .hasRoom = []() { return isReady(c_txe); },
    .put =
        [](uint8_t b) {
            while (!isReady(c_txe));
            data() = b;
        },
    // USB holds the host back while the buffers of the chip are full.
    .rxOpen = []() {},
    .rxClose = []() {},
};

}  // namespace

void psyqo::installFT232HDriver(const FT232HBoard& board) {
    s_board = board;
    HostLink::install(&c_driver);
}
