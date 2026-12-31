/*

MIT License

Copyright (c) 2022 PCSX-Redux authors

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

#include <EASTL/functional.h>
#include <stdint.h>

#include <coroutine>

#include "psyqo/suspended-coroutine.hh"
#include "psyqo/task.hh"

namespace psyqo {

/**
 * @brief The base CDRom class.
 *
 * @details The CDRom system is meant to be swappable between multiple
 * implementations, so the base class is a pure abstraction. This allows
 * the ISO9660 parser to be used with any CDRom implementation.
 */

class CDRom {
    struct ReadSectorsAwaiter {
        ReadSectorsAwaiter(uint32_t sector, uint32_t count, void *buffer, CDRom &cdrom)
            : m_sector(sector), m_count(count), m_buffer(buffer), m_cdrom(cdrom) {}
        constexpr bool await_ready() const { return false; }
        template <typename U>
        void await_suspend(std::coroutine_handle<U> handle) {
            const auto id = m_waiting.suspend(handle);
            m_cdrom.readSectors(m_sector, m_count, m_buffer, [this, id](bool result) {
                if (!SuspendedCoroutine::isWaiting(id)) return;
                m_result = result;
                m_waiting.resume();
            });
        }
        bool await_resume() { return m_result; }

      private:
        uint32_t m_sector;
        uint32_t m_count;
        void *m_buffer;
        CDRom &m_cdrom;
        bool m_result;
        SuspendedCoroutine m_waiting;
    };

  public:
    virtual ~CDRom() {}
    /**
     * @brief An asynchronous read request.
     *
     * @details This struct serves as a persistent storage for an asynchronous read
     * request. Its purpose is to be embedded outside of the device class, so it can
     * keep track of the current state of the request.
     */
    struct ReadRequest {
        uint32_t LBA = 0;        ///< The first sector.
        uint32_t count = 0;      ///< The number of sectors.
        void *buffer = nullptr;  ///< At least 2048 bytes per sector.
    };

    /**
     * @brief Read sectors from the CDRom.
     *
     * @details The function will make reasonable attempts at reading the
     * disk, but it is not guaranteed to succeed. Failures may be caused
     * by the disk being faulty, the lid being opened, or no valid disk
     * being present. Only one operation can be in progress at a time.
     *
     * @param sector The first sector to read, as an LBA.
     * @param count The number of sectors to read.
     * @param buffer The buffer to read into, of 2048 bytes per sector.
     * @param callback The callback to call when the read is done. It will be called
     * from the main thread when possible. Its one argument is a boolean indicating
     * whether the read was successful.
     */
    virtual void readSectors(uint32_t sector, uint32_t count, void *buffer, eastl::function<void(bool)> &&callback) = 0;

    /**
     * @brief Schedule a read operation.
     *
     * @details This is a convenience function that will schedule a read operation
     * and return a task that can be waited on.
     *
     * @param sector The first sector to read, as an LBA.
     * @param count The number of sectors to read.
     * @param buffer The buffer to read into, of 2048 bytes per sector.
     * @return A task that can be queued into a `TaskQueue`
     */
    TaskQueue::Task scheduleReadSectors(uint32_t sector, uint32_t count, void *buffer);

    /**
     * @brief Schedule a read operation.
     *
     * @details This is a convenience function that will schedule a read operation
     * and return a task that can be waited on. The difference with `scheduleReadSectors`
     * is that this method will read its arguments right before the operation is
     * processed, so the request data can be filled in at the last moment. The
     * request has to stay valid until then.
     *
     * @param[in] request The request to schedule.
     * @return A task that can be queued into a `TaskQueue`
     */
    TaskQueue::Task scheduleReadRequest(const ReadRequest *request);

    /**
     * @brief Wrapper around the readSectors method for coroutines.
     *
     * @details This method will return an `Awaiter` object that can be used to
     * suspend the coroutine until the read operation is complete. This is
     * meant to be used in conjunction with the `co_await` keyword, in a coroutine.
     *
     * A coroutine that is destroyed while it waits is not resumed, but the read goes on
     * to its last sector, and still writes to `buffer`. One that is part of the coroutine,
     * or freed along with it, is too short-lived for that: keep the buffer, or the whole
     * coroutine, until the device is done, which is when `CDRomDevice::isIdle` returns true.
     *
     * @param sector The first sector to read, as an LBA.
     * @param count The number of sectors to read.
     * @param buffer The buffer to read into, of 2048 bytes per sector.
     * @return ReadSectorsAwaiter The awaitable object to be used with the `co_await` keyword.
     */
    ReadSectorsAwaiter readSectorsForCoroutine(uint32_t sector, uint32_t count, void *buffer) {
        return {sector, count, buffer, *this};
    }
};

}  // namespace psyqo
