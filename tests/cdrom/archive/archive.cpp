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

// An archive made by psyqo-paths/tools/mkarchive.lua, read off the disc by the
// ArchiveManager. setup.lua packs the files, and this makes the same ones.

#include <stdint.h>

#include "common/hardware/pcsxhw.h"
#include "common/kernel/pcdrv.h"
#include "common/syscalls/syscalls.h"
#include "psyqo-paths/archive-manager.hh"
#include "psyqo-paths/str-player.hh"
#include "psyqo/application.hh"
#include "psyqo/cdrom-device.hh"
#include "psyqo/coroutine.hh"
#include "psyqo/iso9660-parser.hh"
#include "psyqo/scene.hh"

namespace {

using psyqo::Buffer;
using psyqo::paths::ArchiveManager;
using Entry = ArchiveManager::IndexEntry;

class ArchiveTest final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::CDRomDevice m_cdrom;
    psyqo::ISO9660Parser m_parser = psyqo::ISO9660Parser(&m_cdrom);
    ArchiveManager m_archive;
    psyqo::Coroutine<> m_coroutine;
    psyqo::Coroutine<> runChecks();
};

class TestScene final : public psyqo::Scene {};

ArchiveTest app;
TestScene scene;
unsigned s_failures = 0;

void check(const char* name, bool pass, uint32_t value) {
    if (!pass) s_failures++;
    ramsyscall_printf("%-50s %6d  %s\n", name, value, pass ? "PASS" : "FAIL");
}

struct Random {
    uint32_t state = 0x12345678;
    uint8_t next() {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state >> 8;
    }
};

// See write() in setup.lua.
bool matches(const Buffer<uint8_t>& data, uint32_t runs, uint32_t noise) {
    if (data.size() != runs + noise) return false;
    Random random;
    uint32_t i = 0;
    while (i < runs) {
        const uint8_t r = random.next();
        for (unsigned n = 0; n <= (r & 7) && i < runs; n++, i++) {
            if (data[i] != 'a' + (r >> 4)) return false;
        }
    }
    for (; i < runs + noise; i++) {
        if (data[i] != random.next()) return false;
    }
    return true;
}

[[noreturn]] void finish() {
    if (s_failures == 0) ramsyscall_printf("archive: all checks passed\n");
    pcsx_exit(s_failures != 0);
    PCexitBreak(s_failures != 0);
    while (1);
}

}  // namespace

psyqo::Coroutine<> ArchiveTest::runChecks() {
    co_await m_cdrom.reset();
    const bool ready = co_await m_archive.initialize("TEST.ARC;1", m_parser);
    check("initialize", ready, ready);
    if (!ready) finish();

    // NRV2E adds a bit to each of the 8000 random bytes at the end of "mixed", which
    // makes it the file that needs the most room: 1000 bytes and a few.
    const uint32_t margin = m_archive.getSafeMarginLength();
    check("margin", margin >= 800 && margin <= 1040, margin);

    const Entry* entry = m_archive.getIndexEntry("runs");
    check("runs: compressed", entry && entry->getCompressionMethod() == Entry::Method::UCL_NRV2E, 0);
    Buffer<uint8_t> data = co_await m_archive.readFile(entry, m_cdrom);
    check("runs: contents", matches(data, 60000, 0), data.size());

    entry = m_archive.getIndexEntry("noise");
    check("noise: stored", entry && entry->getCompressionMethod() == Entry::Method::NONE, 0);
    data = co_await m_archive.readFile(entry, m_cdrom);
    check("noise: contents", matches(data, 0, 65536), data.size());

    entry = m_archive.getIndexEntry("mixed");
    check("mixed: compressed", entry && entry->getCompressionMethod() == Entry::Method::UCL_NRV2E, 0);
    data = co_await m_archive.readFile(entry, m_cdrom);
    check("mixed: contents", matches(data, 40000, 8000), data.size());

    // This one gets smaller, but its 40000 random bytes would need a margin of over 4600,
    // and the header can hold 4095.
    entry = m_archive.getIndexEntry("margin");
    check("margin: stored", entry && entry->getCompressionMethod() == Entry::Method::NONE, 0);
    data = co_await m_archive.readFile(entry, m_cdrom);
    check("margin: contents", matches(data, 14000, 40000), data.size());

    entry = m_archive.getIndexEntry(uint64_t(5));
    check("a file found by a number", entry != nullptr, 0);
    data = co_await m_archive.readFile(entry, m_cdrom);
    check("number: contents", matches(data, 3000, 0), data.size());

    // Too big to be loaded, so its sectors are read where they are.
    uint32_t lba = 0;
    uint32_t sectors = 0;
    const bool found = psyqo::paths::resolveMovie(m_archive, "stream", &lba, &sectors);
    check("stream: sectors", found && sectors == 1100, sectors);
    data.resize(2048);
    const uint32_t* words = reinterpret_cast<const uint32_t*>(data.data());
    bool read = co_await m_cdrom.readSectorsForCoroutine(lba, 1, data.data());
    check("stream: first sector", read && words[0] == 0, words[0]);
    read = co_await m_cdrom.readSectorsForCoroutine(lba + sectors - 1, 1, data.data());
    check("stream: last sector", read && words[0] == 1099, words[0]);
    finish();
}

void ArchiveTest::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
    m_cdrom.prepare();
}

void ArchiveTest::createScene() {
    pushScene(&scene);
    ArchiveManager::registerUCL_NRV2EDecompressor();
    m_coroutine = runChecks();
    m_coroutine.resume();
}

int main() { return app.run(); }
