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

#include "common/hardware/dma.h"
#include "common/hardware/hwregs.h"
#include "common/hardware/spu.h"

#define SPU_RAM_FIFO HW_U16(0x1f801da8)

static inline void spuTransferStop(void) {
    SPU_CTRL &= ~0x0030;
    while ((SPU_STATUS & 0x0030) != 0);
}

// Uploads exactly `size` bytes to SPU RAM at `spuAddr`. `data` must be 4-byte aligned and `size`
// even: SPU RAM is written in halfwords, so an odd size also writes a zero byte after the last
// one. Sample data is ADPCM, whole 16-byte blocks. Whole 64-byte blocks go by DMA; a shorter tail
// goes through the manual-write FIFO, so nothing past the end of `data` is written to SPU RAM.
static inline void spuUploadRAM(uint32_t spuAddr, const uint8_t* data, uint32_t size) {
    uint32_t blocks = size >> 6;
    uint32_t tail = size & 0x3f;

    if (blocks) {
        // Return the transfer mode to stop before reprogramming the address. Without it, on
        // hardware only the first of several back-to-back uploads reaches SPU RAM intact.
        spuTransferStop();
        SPU_RAM_DTA = spuAddr >> 3;
        SPU_CTRL = (SPU_CTRL & ~0x0030) | 0x0020;
        while ((SPU_STATUS & 0x0030) != 0x0020);
        SBUS_DEV4_CTRL &= ~0x0f000000;
        DMA_CTRL[DMA_SPU].MADR = (uint32_t)data;
        DMA_CTRL[DMA_SPU].BCR = (blocks << 16) | 0x10;
        DMA_CTRL[DMA_SPU].CHCR = 0x01000201;
        while ((DMA_CTRL[DMA_SPU].CHCR & 0x01000000) != 0);
        // The DMA finishing does not mean the SPU has written everything yet: leaving DMA mode
        // now loses the last ~50-60 bytes on hardware. SPUSTAT bit 7 sets once the data has
        // landed (bit 10 never reads busy here). After a one-block transfer bit 7 can still be
        // set from before it, so wait for it to clear first, then to set. The bounds cover
        // emulators that never change it.
        for (unsigned i = 0; i < 65536 && (SPU_STATUS & 0x0080) != 0; i++);
        for (unsigned i = 0; i < 65536 && (SPU_STATUS & 0x0080) == 0; i++);
    }

    if (tail) {
        const uint8_t* p = data + (blocks << 6);
        spuTransferStop();
        SPU_RAM_DTA = (spuAddr + (blocks << 6)) >> 3;
        for (uint32_t i = 0; i < tail; i += 2) {
            uint16_t lo = p[i];
            uint16_t hi = (i + 1 < tail) ? p[i + 1] : 0;
            SPU_RAM_FIFO = lo | (hi << 8);
        }
        SPU_CTRL = (SPU_CTRL & ~0x0030) | 0x0010;
        while ((SPU_STATUS & 0x0030) != 0x0010);
        // SPUSTAT bit 10 is the transfer busy flag. The bound covers emulators that never set it.
        for (unsigned i = 0; i < 65536 && (SPU_STATUS & 0x0400) != 0; i++);
    }

    SPU_CTRL &= ~0x0030;
}
