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

#include "common/hardware/irq.h"
#include "common/hardware/hwregs.h"
#include "psyqo/application.hh"
#include "psyqo/gpu.hh"
#include "psyqo/hardware/gpu.hh"
#include "psyqo/kernel.hh"

// psyqo with its interrupt handlers and its GPU running, as Application::run()
// has them, for as long as this object lives. Starting it empties the kernel's
// exception handler queues and events, which a resident debugger and the PCDRV
// calls of the report need, so they are put back at the end.
class LiveGPU {
  public:
    LiveGPU();
    ~LiveGPU();

    static psyqo::GPU& gpu();
    // What Application::run() does after each frame.
    static void flip();
    static psyqo::GPU::Configuration config(psyqo::GPU::Interlace interlace = psyqo::GPU::Interlace::PROGRESSIVE);

    // Whether this runs in an interrupt handler: the CPU turns interrupts off on the way in.
    static bool inInterrupt() { return (psyqo::Kernel::Internal::getCop0Status() & 1) == 0; }
    static uint16_t readPixel(int16_t x, int16_t y);

    // Read back from a rectangle drawn right after GPU::initialize().
    static inline uint16_t s_firstPixel = 0;

  private:
    uint32_t m_status;
};
