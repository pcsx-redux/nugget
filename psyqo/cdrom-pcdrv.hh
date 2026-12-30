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

#include <EASTL/fixed_string.h>

#include "cdrom.hh"
#include "common/kernel/pcdrv.h"

namespace psyqo {
/**
 * @brief Reads sectors from a disc image on the host, through PCDRV.
 *
 * @details This takes the place of `CDRomDevice` during development, with an
 * emulator or a debugger which has PCDRV. The image has to be raw, with 2352
 * bytes per sector and the 2048 bytes of data starting at byte 24, as in Mode 2
 * Form 1.
 */
class CDRomPCDrv final : public CDRom {
  public:
    /**
     * @brief Sets the name of the image. It is only opened at the first use.
     *
     * @param isoName The name of the file on the host.
     */
    CDRomPCDrv(const char *isoName) : m_isoName(isoName) {}

    /**
     * @brief Opens the image if this was not done yet.
     *
     * @return Whether the image is open.
     */
    bool ensureOpen() {
        if (m_isoHandle < 0) {
            PCinit();
            m_isoHandle = PCopen(m_isoName.c_str(), 0, 0);
        }
        return m_isoHandle >= 0;
    }

    /**
     * @brief Reads sectors from the image.
     *
     * @details This blocks until everything is read, and calls the callback
     * before it returns.
     *
     * @param sector The first sector to read, as an LBA.
     * @param count The number of sectors to read.
     * @param buffer The buffer to read into, of 2048 bytes per sector.
     * @param callback The callback to call at the end, with whether it worked.
     */
    void readSectors(uint32_t sector, uint32_t count, void *buffer, eastl::function<void(bool)> &&callback) override;

  private:
    int m_isoHandle = -1;
    eastl::fixed_string<char, 256> m_isoName;
};
}  // namespace psyqo
