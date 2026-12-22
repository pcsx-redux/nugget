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
/*
 * Polled GP0/VRAM helpers for tests that read pixels back. Every wait gives up
 * after a fixed number of polls and counts in g_gpuTimeouts, so a stuck GPU
 * ends in a failed assert and not in a hang.
 */

#pragma once

#include <stdint.h>

#include "common/hardware/gpu.h"
#include "common/hardware/hwregs.h"

static unsigned g_gpuTimeouts = 0;
// Reads that ran to the end. A test compares it with the number it asked for.
static unsigned g_gpuReads = 0;

static inline int gpuPoll(uint32_t bits, unsigned polls) {
    for (unsigned i = 0; i < polls; i++) {
        if ((GPU_STATUS & bits) == bits) return 1;
    }
    g_gpuTimeouts++;
    return 0;
}

static inline int gpuWaitFor(uint32_t bits) { return gpuPoll(bits, 2000000); }

// Bit 27 stays 0 while no VRAM read is pending, so waiting for it has to give
// up and be counted. Returns 1 if it was; the count is put back.
static inline int gpuTimeoutIsSeen(void) {
    unsigned before = g_gpuTimeouts;
    int found = gpuPoll(0x08000000, 1000);
    int seen = !found && g_gpuTimeouts == before + 1;
    g_gpuTimeouts = before;
    return seen;
}

// Bits 26 and 28: the last command is done and the FIFO is empty.
static inline void gpuWaitIdle(void) { gpuWaitFor(0x14000000); }

static inline uint32_t gpuXY(int x, int y) { return ((uint32_t)(y & 0xffff) << 16) | (uint32_t)(x & 0xffff); }

// GP1(00h), polled transfers, drawing area over the whole 1024x512.
static inline void gpuBasicSetup(void) {
    GPU_STATUS = 0x00000000;
    GPU_STATUS = 0x04000001;
    GPU_DATA = 0xe3000000;
    GPU_DATA = 0xe4000000 | 1023 | (511 << 10);
    GPU_DATA = 0xe5000000;
    GPU_DATA = 0xe2000000;
    GPU_DATA = 0xe6000000;
    GPU_DATA = 0xe1000400;
}

// w * h must be even. A null src uploads the constant.
static inline void gpuUpload(int x, int y, int w, int h, const uint16_t* src, uint16_t value) {
    unsigned words = (unsigned)(w * h) / 2;
    gpuWaitIdle();
    GPU_DATA = 0xa0000000;
    GPU_DATA = gpuXY(x, y);
    GPU_DATA = gpuXY(w, h);
    for (unsigned i = 0; i < words; i++) {
        if ((i & 7) == 0) gpuWaitFor(0x02000000);
        GPU_DATA = src ? (src[i * 2] | ((uint32_t)src[i * 2 + 1] << 16)) : (value | ((uint32_t)value << 16));
    }
    gpuWaitIdle();
}

static inline void gpuRead(int x, int y, int w, int h, uint16_t* dst) {
    unsigned words = (unsigned)(w * h) / 2;
    gpuWaitIdle();
    GPU_DATA = 0xc0000000;
    GPU_DATA = gpuXY(x, y);
    GPU_DATA = gpuXY(w, h);
    if (!gpuWaitFor(0x08000000)) return;
    for (unsigned i = 0; i < words; i++) {
        uint32_t v = GPU_DATA;
        dst[i * 2] = v & 0xffff;
        dst[i * 2 + 1] = v >> 16;
    }
    g_gpuReads++;
    gpuWaitIdle();
}
