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

#include <EASTL/fixed_string.h>
#include <EASTL/functional.h>
#include <EASTL/string_view.h>

#include <coroutine>

#include "psyqo/cdrom.hh"
#include "psyqo/task.hh"

namespace psyqo {

/**
 * @brief An ISO9660 parser.
 *
 * @details This class is a simple ISO9660 parser. It is not meant to be a full
 * implementation, but rather a simple parser that can be used to find the
 * files to be loaded.
 *
 * A coroutine that is destroyed while it waits for one of these methods is not
 * resumed, but the operation goes on. The parser has to live until the CDRom
 * device is done, see `CDRomDevice::isIdle`.
 */

class ISO9660Parser {
  public:
    /**
     * @brief An ISO9660 directory entry.
     *
     * @details This struct represents a single directory entry in an ISO9660.
     * It's not necessarily complete at the moment.
     */
    struct DirEntry {
        uint32_t LBA = 0;   ///< The first sector.
        uint32_t size = 0;  ///< The size in bytes.

        /**
         * @brief The name on the disc, with the `;1` of files, cut to 14
         * characters.
         */
        eastl::fixed_string<char, 15, false> name;

        /**
         * @brief What the entry is. `INVALID` means that nothing was found.
         */
        enum { INVALID, FILE, DIRECTORY, CURRENT_DIR, PARENT_DIR } type = INVALID;
    };

    /**
     * @brief An asynchronous read request.
     *
     * @details This struct serves as a persistent storage for an asynchronous read
     * request. Its purpose is to be embedded outside of the parser, so it can
     * keep track of the current state of the request. IMPORTANT: The buffer
     * pointer needs to hold at least enough sectors to hold the file. The size of
     * the buffer needs to be a multiple of 2048, even if that of the file isn't.
     * The buffer is not owned by the parser, and it's the user's responsibility
     * to ensure it's valid during the whole request.
     */
    struct ReadRequest {
        struct DirEntry entry;   ///< The file to read, as `getDirentry` fills it.
        void* buffer = nullptr;  ///< Where to read it.
    };

    /**
     * @brief The ISO9660Parser constructor.
     *
     * @details This constructor takes a CDRom device as a parameter. It will
     * use that device to read the structure of the ISO9660 filesystem.
     *
     * @param cdrom The CDRom device to use.
     */
    ISO9660Parser(CDRom* cdrom) : m_cdrom(cdrom) {}

    /**
     * @brief Initializes the parser.
     *
     * @details This method initializes the basic internal structures of the parser.
     * It must be called before any other method. If the underlying CDRom device
     * fails reading, or if the filesystem is not an ISO9660, the callback or task
     * will fail. It can be called multiple times, and has to be called when the user
     * changes the disc in the drive.
     *
     * @param callback Called with whether it worked.
     */
    void initialize(eastl::function<void(bool success)> callback);
    TaskQueue::Task scheduleInitialize();
    struct InitializeAwaiter {
        InitializeAwaiter(ISO9660Parser& parser) : m_parser(parser) {}
        ~InitializeAwaiter() {
            if (m_waiting) m_parser.abandon();
        }
        bool await_ready() const { return false; }
        template <typename U>
        void await_suspend(std::coroutine_handle<U> handle) {
            m_waiting = true;
            m_parser.initialize([handle, this](bool success) {
                m_waiting = false;
                m_success = success;
                handle.resume();
            });
        }
        bool await_resume() { return m_success; }

      private:
        ISO9660Parser& m_parser;
        bool m_success;
        bool m_waiting = false;
    };
    InitializeAwaiter initialize() { return InitializeAwaiter(*this); }

    /**
     * @brief Get the Direntry object for a given path.
     *
     * @details This method looks up the directory entry for a given path. It will
     * fail if the CDRom device fails reading the disk, or if the parser hasn't been
     * initialized yet. If the directory entry is not found, the callback or task
     * will still be successful, but the directory entry will be invalid. The path
     * isn't copied, so its characters have to stay valid until the lookup is done.
     * Several lookups can be scheduled on one parser, and a queue holding them can
     * run more than once. The task allocates memory to hold its parameters.
     *
     * Names are compared as they are on the disc, and files have a version there:
     * "DATA/LEVEL1.BIN;1" is found, "DATA/LEVEL1.BIN" and "data/level1.bin;1" are not.
     * A leading `/` is optional, and "/" or an empty path is the root directory.
     *
     * @param[in] path The path to look for, with `/` between the names, and with
     * the `;1` version suffix of files. The case matters.
     * @param[out] entry The DirEntry object to fill. Has to stay valid until the
     * lookup is done.
     * @param[in] callback Called with whether the lookup worked, which it also
     * did when nothing was found.
     */
    void getDirentry(eastl::string_view path, DirEntry* entry, eastl::function<void(bool success)> callback);
    TaskQueue::Task scheduleGetDirentry(eastl::string_view path, DirEntry* entry);
    struct GetDirentryAwaiter {
        GetDirentryAwaiter(ISO9660Parser& parser, eastl::string_view path, DirEntry* entry)
            : m_parser(parser), m_path(path), m_entry(entry) {}
        ~GetDirentryAwaiter() {
            if (m_waiting) m_parser.abandon();
        }
        bool await_ready() const { return false; }
        template <typename U>
        void await_suspend(std::coroutine_handle<U> handle) {
            m_waiting = true;
            m_parser.getDirentry(m_path, m_entry, [handle, this](bool success) {
                m_waiting = false;
                m_success = success;
                handle.resume();
            });
        }
        bool await_resume() { return m_success; }

      private:
        ISO9660Parser& m_parser;
        eastl::string_view m_path;
        DirEntry* m_entry;
        bool m_success;
        bool m_waiting = false;
    };
    GetDirentryAwaiter getDirentry(eastl::string_view path, DirEntry* entry) {
        return GetDirentryAwaiter(*this, path, entry);
    }

    /**
     * @brief Walk the entries of a directory.
     *
     * @details This method reads every sector of the directory `dir`, and calls
     * `visitor` once per entry, in the order they appear on the disc, with the
     * entry's name as recorded on the disc (including the `;1` version suffix of
     * files) and its parsed DirEntry. The `.` and `..` entries are passed too,
     * as CURRENT_DIR and PARENT_DIR. The name only lives for the duration of the
     * call, and the visitor must not call into the parser. Returning true from
     * the visitor stops the walk. Then `callback` is called, with false if the
     * CDRom device failed reading, if the parser isn't initialized, or if `dir`
     * isn't a directory; stopping early still counts as success. `dir` is
     * copied, so it doesn't need to outlive the call.
     *
     * @param[in] dir The directory to walk, as returned by getDirentry.
     * @param[in] visitor Called for each entry; returns true to stop the walk.
     * @param[in] callback Called at the end, with whether it worked.
     */
    void walkDirectory(const DirEntry& dir,
                       eastl::function<bool(eastl::string_view name, const DirEntry& entry)> visitor,
                       eastl::function<void(bool success)> callback);
    TaskQueue::Task scheduleWalkDirectory(
        const DirEntry& dir, eastl::function<bool(eastl::string_view name, const DirEntry& entry)> visitor);
    struct WalkDirectoryAwaiter {
        WalkDirectoryAwaiter(ISO9660Parser& parser, const DirEntry& dir,
                             eastl::function<bool(eastl::string_view name, const DirEntry& entry)> visitor)
            : m_parser(parser), m_dir(dir), m_visitor(eastl::move(visitor)) {}
        ~WalkDirectoryAwaiter() {
            if (m_waiting) m_parser.abandon();
        }
        bool await_ready() const { return false; }
        template <typename U>
        void await_suspend(std::coroutine_handle<U> handle) {
            m_waiting = true;
            m_parser.walkDirectory(m_dir, eastl::move(m_visitor), [handle, this](bool success) {
                m_waiting = false;
                m_success = success;
                handle.resume();
            });
        }
        bool await_resume() { return m_success; }

      private:
        ISO9660Parser& m_parser;
        DirEntry m_dir;
        eastl::function<bool(eastl::string_view name, const DirEntry& entry)> m_visitor;
        bool m_success;
        bool m_waiting = false;
    };
    WalkDirectoryAwaiter walkDirectory(const DirEntry& dir,
                                       eastl::function<bool(eastl::string_view name, const DirEntry& entry)> visitor) {
        return WalkDirectoryAwaiter(*this, dir, eastl::move(visitor));
    }

    /**
     * @brief Read a file asynchronously.
     *
     * @details This method reads a file asynchronously. It will read the file
     * from the given `entry` in the `ReadRequest`, and will read the number of
     * sectors corresponding to the entry's size. The buffer is specified by
     * the `buffer` field in the `ReadRequest`, and must be large enough to
     * hold the whole file. This method is mainly a helper around the CDRom
     * device's `readSectors` method.
     *
     * @param[in] request The request to process. It is read when the task runs,
     * and has to stay valid until then.
     */
    TaskQueue::Task scheduleReadRequest(const ReadRequest* request);

    /**
     * @brief Returns the state of the parser.
     *
     * @details This method returns true if the parser was initialized successfully,
     * and false otherwise.
     *
     * @return Whether the parser is initialized.
     */
    bool initialized() { return m_initialized; }

    /**
     * @brief Returns the CDRom object used by the parser.
     *
     * @return The CDRom object.
     */
    CDRom* getCDRom() { return m_cdrom; }

  private:
    void parseDirEntry(const uint8_t* data, DirEntry* entry);
    eastl::string_view getEntryName(const uint8_t* data);
    void findDirEntry();
    void walkSector();
    void walkDone(bool success);
    void abandon();

    uint8_t m_buffer[2048];
    eastl::function<void(bool success)> m_callback = nullptr;
    eastl::string_view m_path;
    DirEntry* m_dirEntry = nullptr;
    CDRom* m_cdrom = nullptr;
    uint32_t m_cachedLBA = 0;
    DirEntry m_root;
    DirEntry m_cachedEntry;
    eastl::fixed_string<char, 128> m_cachedPath;
    bool m_initialized = false;
    eastl::function<bool(eastl::string_view name, const DirEntry& entry)> m_walkVisitor = nullptr;
    uint32_t m_walkLBA = 0;
    uint32_t m_walkEnd = 0;
};

}  // namespace psyqo
