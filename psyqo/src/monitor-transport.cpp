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

#include "psyqo/src/monitor-transport.hh"

#include <stdint.h>

#include "monitor/watchdog.h"
#include "psyqo/host-link.hh"

// What monitor/link.h wants from a link, over the driver in use.
#define MONITOR_LINK_EXTERNAL
#define MONITOR_LINK_IS_STREAM 1
// Each poll goes through the driver, which takes at least 20 cycles: 3.5 ms or
// more, 40 byte times at 115200.
#define MONITOR_STOP_QUIET_SPINS 6000
// Per frame of the program. What is left is for the next one.
#define MONITOR_STOP_MAX_BYTES 1024

namespace psyqo::Monitor::Wire {

static inline void linkInit() {}
static inline void linkRxOpen() { HostLink::get()->rxOpen(); }
static inline void linkRxClose() { HostLink::get()->rxClose(); }
static inline uint8_t linkGetByte() { return HostLink::get()->get(); }
static inline void linkPutByte(uint8_t b) { HostLink::get()->put(b); }
static inline int linkTryGetByte(uint8_t* b) {
    const auto* driver = HostLink::get();
    if (!driver->hasData()) return 0;
    *b = driver->get();
    return 1;
}

#include "monitor/transport.c"

}  // namespace psyqo::Monitor::Wire
