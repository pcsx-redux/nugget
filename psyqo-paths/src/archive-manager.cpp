/*

MIT License

Copyright (c) 2025 PCSX-Redux authors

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

#include "psyqo-paths/archive-manager.hh"

#include "EASTL/algorithm.h"
#include "lz4/lz4.h"
#include "psyqo-paths/src/make-room.hh"
#include "psyqo/kernel.hh"
#include "psyqo/utility-polyfill.h"
#include "ucl-demo/n2e-d.h"

eastl::array<void (psyqo::paths::ArchiveManager::*)(const psyqo::paths::ArchiveManager::IndexEntry*),
             psyqo::toUnderlying(psyqo::paths::ArchiveManager::IndexEntry::Method::COUNT)>
    psyqo::paths::ArchiveManager::s_decompressors = {nullptr};

psyqo::paths::ArchiveManager::~ArchiveManager() {
    Kernel::assert(!m_pending, "ArchiveManager destroyed in the middle of a read");
}

void psyqo::paths::ArchiveManager::setupInitQueue(eastl::string_view archiveName, ISO9660Parser& parser,
                                                  eastl::function<void(bool)>&& callback) {
    startInitQueue(eastl::move(callback));
    if (!parser.initialized()) {
        m_queue.then(parser.scheduleInitialize());
    }
    m_archiveName = archiveName;
    m_queue
        .then([this, parser = &parser](auto task) {
            parser->getDirentry(m_archiveName, &m_archiveDirentry, [task](bool success) { task->complete(success); });
        })
        .then([this](auto task) {
            // A name that is not on the disc is a successful lookup of an invalid entry.
            task->complete(m_archiveDirentry.type == ISO9660Parser::DirEntry::FILE);
        });
    finishInitQueue(*parser.getCDRom());
}

void psyqo::paths::ArchiveManager::setupInitQueue(uint32_t LBA, CDRom& device, eastl::function<void(bool)>&& callback) {
    startInitQueue(eastl::move(callback));
    m_archiveDirentry.LBA = LBA;
    finishInitQueue(device);
}

void psyqo::paths::ArchiveManager::startInitQueue(eastl::function<void(bool)>&& callback) {
    Kernel::assert(!m_pending, "Only one action can be performed at a time");
    m_queue.reset();
    m_pending = true;
    m_success = false;
    m_initCallback = eastl::move(callback);
}

void psyqo::paths::ArchiveManager::finishInitQueue(CDRom& device) {
    m_queue
        .then([this](auto task) {
            if (!makeRoom(m_index, 2048 / sizeof(IndexEntry))) {
                task->reject();
                return;
            }
            m_request.LBA = m_archiveDirentry.LBA;
            m_request.count = 1;
            m_request.buffer = m_index.data();
            task->resolve();
        })
        .then(device.scheduleReadRequest(&m_request))
        .then([this](auto task) {
            eastl::string_view signature = {reinterpret_cast<const char*>(m_index.data()), 8};
            if (signature != "PSX-ARC1") {
                task->reject();
                return;
            }
            auto indexSectorCount = getIndexSectorCount();
            if (!makeRoom(m_index, indexSectorCount * 2048 / sizeof(IndexEntry))) {
                task->reject();
                return;
            }
            m_request.count = indexSectorCount;
            m_request.buffer = m_index.data();
            task->resolve();
        })
        .then(device.scheduleReadRequest(&m_request))
        .then([this](auto task) {
            m_success = true;
            m_index.resize(getIndexCount() + 1);
            // PCSX-Redux's authoring tool counts the sectors of its files from the
            // start of the disc, mkarchive from the start of the archive. In the
            // second case the first file comes right after the index.
            uint32_t first = 0xffffffff;
            for (uint32_t i = 1; i < m_index.size(); i++) first = eastl::min(first, m_index[i].getSectorOffset());
            m_filesLBA = first < (m_archiveDirentry.LBA + getIndexSectorCount()) ? m_archiveDirentry.LBA : 0;
            task->resolve();
        })
        .finally([this](auto queue) {
            m_pending = false;
            if (!m_success) m_index.clear();
            auto callback = eastl::move(m_initCallback);
            m_initCallback = nullptr;
            if (callback) {
                callback(m_success);
            } else {
                completeScheduled(m_success);
            }
        });
}

const psyqo::paths::ArchiveManager::IndexEntry* psyqo::paths::ArchiveManager::getIndexEntry(
    eastl::string_view path) const {
    uint64_t hash = djb::hash<uint64_t>(path.data(), path.size());
    return getIndexEntry(hash);
}

const psyqo::paths::ArchiveManager::IndexEntry* psyqo::paths::ArchiveManager::getIndexEntry(uint64_t hash) const {
    if (!m_success) return nullptr;
    const IndexEntry* first = &m_index[1];
    const IndexEntry* last = first + getIndexCount();
    const IndexEntry* entry =
        eastl::lower_bound(first, last, hash, [](const IndexEntry& e, uint64_t hash) { return e.hash < hash; });
    if (entry != last && entry->hash == hash) {
        return entry;
    }
    return nullptr;
}

void psyqo::paths::ArchiveManager::setupQueue(const IndexEntry* entry, CDRom& device,
                                              eastl::function<void(Buffer<uint8_t>&&)>&& callback, uint32_t id) {
    Kernel::assert(!m_pending, "Only one action can be performed at a time");
    // Left over by a scheduled read, in case it runs again.
    if (m_leftBy && (m_leftBy != id)) m_data.clear();
    m_leftBy = 0;
    m_reading = id;
    m_queue.reset();
    m_pending = true;
    m_callback = eastl::move(callback);
    const auto method = entry ? entry->getCompressionMethod() : IndexEntry::Method::NONE;
    Kernel::assert(method != IndexEntry::Method::STREAM,
                   "ArchiveManager: this entry is a stream, use its sectors directly");
    m_queue.finally([this](auto queue) {
        m_pending = false;
        if (!m_callback) {
            // Only a scheduled read has someone to find the data. Otherwise, it was a coroutine,
            // and that is gone.
            if (m_reading == c_notScheduled) m_data.clear();
            m_leftBy = m_data.data() ? m_reading : 0;
            completeScheduled(m_read);
            return;
        }
        // Taken out first: the callback can start the next read.
        auto data = eastl::move(m_data);
        auto callback = eastl::move(m_callback);
        m_callback = nullptr;
        if (!m_read) data.resize(0);
        callback(eastl::move(data));
    });
    m_read = false;
    if (!entry || !canDecompress(method)) {
        m_queue.then([](auto task) { task->reject(); });
        return;
    }
    m_queue
        .then([this, entry](auto task) {
            const uint32_t size = entry->getCompressedSize() * 2048;
            uint32_t total = size;
            if (entry->getCompressionMethod() != IndexEntry::Method::NONE) {
                const uint32_t needed = ((entry->getDecompSize() + 3) & ~3) + getSafeMarginLength();
                total = eastl::max<uint32_t>(needed, size);
            }
            if (!makeRoom(m_data, total)) {
                task->reject();
                return;
            }
            // The buffer of a scheduled read keeps its size: growing it back for the next run could move it.
            if (m_callback) m_data.resize(total);
            m_request.LBA = getIndexEntrySectorStart(entry);
            m_request.count = entry->getCompressedSize();
            m_request.buffer = m_data.data() + total - size;
            task->resolve();
        })
        .then(device.scheduleReadRequest(&m_request))
        .then([this, entry](auto task) {
            auto decompress = s_decompressors[toUnderlying(entry->getCompressionMethod())];
            if (decompress) (this->*decompress)(entry);
            uint32_t decompSize = entry->getDecompSize();
            if (decompSize && m_callback) m_data.resize(decompSize);
            m_read = true;
            task->resolve();
        });
}

psyqo::TaskQueue::Task psyqo::paths::ArchiveManager::scheduleReadFile(uint64_t hash, CDRom& device) {
    return TaskQueue::Task([this, hash, device = &device, id = ++m_lastScheduled](auto task) {
        runScheduled(getIndexEntry(hash), *device, id, task);
    });
}

psyqo::TaskQueue::Task psyqo::paths::ArchiveManager::scheduleReadFile(const IndexEntry* entry, CDRom& device) {
    return TaskQueue::Task(
        [this, entry, device = &device, id = ++m_lastScheduled](auto task) { runScheduled(entry, *device, id, task); });
}

void psyqo::paths::ArchiveManager::runScheduled(const IndexEntry* entry, CDRom& device, uint32_t id,
                                                TaskQueue::Task* task) {
    setupQueue(entry, device, {}, id);
    m_task = task;
    m_queue.run();
}

// Has to come last: the queue the task is in goes on from here, and can start the next operation.
void psyqo::paths::ArchiveManager::completeScheduled(bool success) {
    auto task = m_task;
    m_task = nullptr;
    if (task) task->complete(success);
}

void psyqo::paths::ArchiveManager::decompressUCL_NRV2E(const IndexEntry* entry) {
    uint32_t padding = entry->getPadding();
    n2e_decompress(reinterpret_cast<uint8_t*>(m_request.buffer) + padding, m_data.data());
}

void psyqo::paths::ArchiveManager::decompressLZ4(const IndexEntry* entry) {
    uint32_t padding = entry->getPadding();
    uint32_t srcSize = entry->getCompressedSize() * 2048 - padding;
    uint8_t* src = reinterpret_cast<uint8_t*>(m_request.buffer) + padding;
    lz4_decompress_block(src, src + srcSize, m_data.data());
}
