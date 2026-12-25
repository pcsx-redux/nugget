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

#include "psyqo/cdrom.hh"

// A drive that answers at once, from a small disc in RAM. Sectors 16 to 47 are
// there, the others read as zeroes. It holds an ISO9660 descriptor and a root
// directory, which addFile() adds to. With m_later set, it answers when finish()
// is called instead. A read of sectors to address 0 fails, and is counted.
class FakeCDRom final : public psyqo::CDRom {
  public:
    static constexpr uint32_t c_first = 16;
    static constexpr uint32_t c_count = 32;
    static constexpr uint32_t c_root = 18;

    FakeCDRom() {
        __builtin_memset(s_sectors, 0, sizeof(s_sectors));
        __builtin_memcpy(sector(16), "\1CD001\1", 8);
        record(sector(16) + 156, "\0", 1, c_root, 2048, true);
        m_end = sector(c_root);
        m_end += record(m_end, "\0", 1, c_root, 2048, true);
        m_end += record(m_end, "\1", 1, c_root, 2048, true);
    }

    static uint8_t* sector(uint32_t lba) { return s_sectors[lba - c_first]; }

    void addFile(const char* name, uint32_t lba, uint32_t size) {
        m_end += record(m_end, name, __builtin_strlen(name), lba, size, false);
    }

    static uint32_t record(uint8_t* d, const char* name, uint32_t len, uint32_t lba, uint32_t size, bool directory) {
        const uint32_t total = (33 + len + 1) & ~1;
        d[0] = total;
        __builtin_memcpy(d + 2, &lba, 4);
        __builtin_memcpy(d + 10, &size, 4);
        d[25] = directory ? 2 : 0;
        d[32] = len;
        __builtin_memcpy(d + 33, name, len);
        return total;
    }

    void addDirectory(const char* name, uint32_t lba) {
        m_end += record(m_end, name, __builtin_strlen(name), lba, 2048, true);
    }

    void readSectors(uint32_t lba, uint32_t count, void* buffer, eastl::function<void(bool)>&& callback) override {
        auto done = eastl::move(callback);
        m_lastLBA = lba;
        const bool nowhere = count && !buffer;
        if (nowhere) m_nullReads++;
        m_result = (lba != m_failAt) && !nowhere;
        if (m_result) copy(lba, count, buffer);
        if (m_later) {
            m_done = eastl::move(done);
        } else {
            done(m_result);
        }
    }

    // Answers the read that is waiting, and those that follow from it.
    void finish() {
        while (m_done) {
            auto done = eastl::move(m_done);
            m_done = nullptr;
            done(m_result);
        }
    }

    uint32_t m_failAt = 0;  // reading from this sector fails
    uint32_t m_lastLBA = 0;
    unsigned m_nullReads = 0;
    bool m_later = false;

  private:
    static void copy(uint32_t lba, uint32_t count, void* buffer) {
        uint8_t* out = reinterpret_cast<uint8_t*>(buffer);
        for (uint32_t i = 0; i < count; i++, out += 2048) {
            if (lba + i - c_first < c_count) {
                __builtin_memcpy(out, sector(lba + i), 2048);
            } else {
                __builtin_memset(out, 0, 2048);
            }
        }
    }

    alignas(4) static inline uint8_t s_sectors[c_count][2048];
    uint8_t* m_end;
    eastl::function<void(bool)> m_done;
    bool m_result = false;
};
