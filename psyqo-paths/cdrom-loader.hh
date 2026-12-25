/*

MIT License

Copyright (c) 2023 PCSX-Redux authors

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

#include <EASTL/string_view.h>
#include <stdint.h>

#include <coroutine>

#include "psyqo/buffer.hh"
#include "psyqo/iso9660-parser.hh"
#include "psyqo/task.hh"

namespace psyqo::paths {

/**
 * @brief A class that reads files from the CDRom.
 *
 * @details This class provides a PSYQo path to read files from the CDRom.
 * The way to use it is to instantiate the class somewhere persistent, and
 * then call readFile() with a callback. The callback will be called with
 * the data of the file, or an empty buffer if the file could not be read.
 * This is going to allocate memory in different places. Only one file can
 * be read at a time, but it is safe to call readFile() again from the
 * callback. If preferred, the loader can be cascaded into another `TaskQueue`.
 * Also, for convenience, readFile() can be awaited on using the co_await
 * keyword in a coroutine. If that coroutine is destroyed while it waits, it is
 * not resumed, but the read goes on.
 *
 * Destroying the loader in the middle of a read aborts the program. Keep it, the
 * parser, the path and any buffer given to `setBuffer` until the callback, or
 * when nothing is left to be called, until `CDRomDevice::isIdle` returns true.
 */

class CDRomLoader {
    struct ReadFileAwaiter {
        ReadFileAwaiter(eastl::string_view path, ISO9660Parser &parser, CDRomLoader &loader)
            : m_path(path), m_parser(parser), m_loader(loader) {}
        // Without a callback, the loader only keeps the file until the next read.
        ~ReadFileAwaiter() {
            if (m_waiting) m_loader.m_callback = nullptr;
        }
        constexpr bool await_ready() const { return false; }
        template <typename U>
        void await_suspend(std::coroutine_handle<U> handle) {
            m_waiting = true;
            m_loader.readFile(m_path, m_parser, [handle, this](Buffer<uint8_t> &&data) {
                m_waiting = false;
                m_data = eastl::move(data);
                handle.resume();
            });
        }
        Buffer<uint8_t> await_resume() { return eastl::move(m_data); }

      private:
        eastl::string_view m_path;
        ISO9660Parser &m_parser;
        CDRomLoader &m_loader;
        Buffer<uint8_t> m_data;
        bool m_waiting = false;
    };

  public:
    CDRomLoader() = default;
    CDRomLoader(CDRomLoader &&) = default;
    CDRomLoader &operator=(CDRomLoader &&) = default;
    ~CDRomLoader();

    /**
     * @brief Set the Buffer object for the next read operation.
     *
     * @details This function sets the buffer to be used for the next read
     * operation. By default, the loader will allocate a buffer of the
     * appropriate size for the file being read. However, if the user wants to
     * use an already allocated buffer, they can use this function to set the buffer
     * to be used. That buffer has to hold the size of the file rounded up to
     * whole sectors of 2048 bytes, and be 4 bytes aligned. When its size says that
     * it is too small, the file is not read, which is reported like any other
     * failure to read it.
     *
     * @param buffer The buffer to be used for the next read operation.
     */
    void setBuffer(Buffer<uint8_t> &&buffer) {
        m_data = eastl::move(buffer);
        m_leftBy = 0;
    }

    /**
     * @brief Reads a file from the CDRom.
     *
     * @param path The path to the file to read, as it is on the disc, such as
     * "DATA/LEVEL1.BIN;1": upper case usually, and with the version. The view must be
     * persistent until the callback is called.
     * @param parser The ISO9660Parser to use for reading the file.
     * @param callback The callback to call when the file is read. The callback
     * will be called with the data of the file, or an empty buffer if the file
     * could not be read, does not exist, or needs more memory than there is. The
     * scheduled variant fails its task then; it hands no data out, so call
     * `setBuffer` with your own buffer before the task runs, and find the data
     * there. The loader keeps that buffer until something else is read, so a queue
     * which holds the task can run again; another task needs `setBuffer` again. A
     * queue can hold several of these, with a call to `setBuffer` in between. The
     * task allocates memory to hold its parameters.
     */
    void readFile(eastl::string_view path, ISO9660Parser &parser,
                  eastl::function<void(Buffer<uint8_t> &&)> &&callback) {
        setupQueue(path, parser, eastl::move(callback));
        m_queue.run();
    }

    /**
     * @brief Creates a task which reads a file from the CDRom.
     *
     * @details See `readFile` for how to get at the data.
     *
     * @param path The path to the file to read. The view must be persistent
     * until the task is over.
     * @param parser The ISO9660Parser to use for reading the file.
     */
    psyqo::TaskQueue::Task scheduleReadFile(eastl::string_view path, ISO9660Parser &parser) {
        return psyqo::TaskQueue::Task([this, path, parser = &parser, id = ++m_lastScheduled](auto task) {
            setupQueue(path, *parser, {}, id);
            m_task = task;
            m_queue.run();
        });
    }
    ReadFileAwaiter readFile(eastl::string_view path, ISO9660Parser &parser) { return {path, parser, *this}; }

  private:
    void setupQueue(eastl::string_view path, ISO9660Parser &parser,
                    eastl::function<void(Buffer<uint8_t> &&)> &&callback, uint32_t id = c_notScheduled);
    static constexpr uint32_t c_notScheduled = 0xffffffff;
    eastl::function<void(Buffer<uint8_t> &&)> m_callback;
    psyqo::TaskQueue m_queue;
    ISO9660Parser::ReadRequest m_request;
    Buffer<uint8_t> m_data;
    eastl::string_view m_path;
    psyqo::TaskQueue::Task *m_task = nullptr;  // the scheduled read under way
    uint32_t m_lastScheduled = 0;
    uint32_t m_reading = 0;  // which scheduled read that is
    uint32_t m_leftBy = 0;   // m_data is what this one left, or else 0
    bool m_pending = false;
    bool m_success = false;
};

}  // namespace psyqo::paths
