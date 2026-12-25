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

#include "psyqo-paths/cdrom-loader.hh"

#include "psyqo/kernel.hh"

psyqo::paths::CDRomLoader::~CDRomLoader() {
    Kernel::assert(!m_pending, "CDRomLoader destroyed in the middle of a read");
}

void psyqo::paths::CDRomLoader::setupQueue(eastl::string_view path, psyqo::ISO9660Parser& parser,
                                           eastl::function<void(Buffer<uint8_t>&&)>&& callback) {
    Kernel::assert(!m_pending, "Only one file can be read at a time");
    // Left over by a scheduled read, in case it ran again.
    if (m_stale) m_data.clear();
    m_stale = false;
    m_queue.reset();
    m_pending = true;
    m_path = path;
    m_callback = eastl::move(callback);
    // A scheduled read can run more than once, so nothing below relies on the first run.
    m_queue.startWith([this](auto task) {
        m_pending = true;
        m_success = false;
        task->resolve();
    });
    if (!parser.initialized()) {
        m_queue.then(parser.scheduleInitialize());
    }
    m_queue
        .then([this, parser = &parser](auto task) {
            parser->getDirentry(m_path, &m_request.entry, [task](bool success) { task->complete(success); });
        })
        .then([this](auto task) {
            // A path that is not on the disc is a successful lookup of an invalid entry.
            if (m_request.entry.type != ISO9660Parser::DirEntry::FILE) {
                task->reject();
                return;
            }
            uint32_t size = (m_request.entry.size + 2047) & ~2047;
            m_data.resize(size);
            m_request.buffer = m_data.data();
            task->resolve();
        })
        .then(parser.scheduleReadRequest(&m_request))
        .then([this](auto task) {
            m_success = true;
            task->resolve();
        })
        .finally([this](auto queue) {
            m_pending = false;
            if (!m_callback) {
                m_stale = true;
                return;
            }
            // Taken out first: the callback can start the next read.
            m_data.resize(m_success ? m_request.entry.size : 0);
            auto data = eastl::move(m_data);
            auto callback = eastl::move(m_callback);
            m_callback = nullptr;
            callback(eastl::move(data));
        });
}
