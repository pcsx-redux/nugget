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

#include <coroutine>

// Two memory cards that are not there, for the memory card manager to work on.
// A transfer suspends its coroutine, which goes on when the test resumes it.

namespace port {

// Enough for the directory and three blocks of data. What is past that reads as
// something that is no directory.
constexpr int SECTORS = 256;

struct Slot {
    uint8_t sectors[SECTORS][128];
    bool present;
    // A sector that times out, and how many more times it does. -1 for none.
    int badSector;
    int failures;
    int reads;
    int loads;  // reads of the first directory sector
};

extern Slot g_slots[2];
extern std::coroutine_handle<> g_waiting;

}  // namespace port

namespace psyqo {

class MemoryCard {
  public:
    enum class Port : uint8_t { Port1, Port2 };
    enum class Error : uint8_t { OK, NoCard, NotFormatted, BadChecksum, BadSector, Timeout, ProtocolError };

    struct Transfer {
        port::Slot *slot;
        int sector;
        uint8_t *to;
        const uint8_t *from;
        Error error = Error::OK;

        bool await_ready() { return false; }
        void await_suspend(std::coroutine_handle<> handle) {
            port::g_waiting = handle;
            if (!slot->present) {
                error = Error::NoCard;
                return;
            }
            if (to) slot->reads++;
            if (to && (sector == 1)) slot->loads++;
            if ((sector == slot->badSector) && (slot->failures > 0)) {
                slot->failures--;
                error = Error::Timeout;
                return;
            }
            for (int i = 0; i < 128; i++) {
                if (!to) {
                    if (sector < port::SECTORS) slot->sectors[sector][i] = from[i];
                } else {
                    to[i] = sector < port::SECTORS ? slot->sectors[sector][i] : 0x5a;
                }
            }
        }
        Error await_resume() { return error; }
    };
    using ReadSectorAwaiter = Transfer;

    void prepare() {}
    Transfer readSector(Port port, int sector, uint8_t *data) {
        return {.slot = &port::g_slots[int(port)], .sector = sector, .to = data, .from = nullptr};
    }
    Transfer writeSector(Port port, int sector, const uint8_t *data) {
        return {.slot = &port::g_slots[int(port)], .sector = sector, .to = nullptr, .from = data};
    }
};

}  // namespace psyqo
