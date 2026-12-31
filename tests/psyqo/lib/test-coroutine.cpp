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

#include "common/hardware/counters.h"
#include "fake-cdrom.hh"
#include "psyqo-paths/archive-manager.hh"
#include "psyqo-paths/cdrom-loader.hh"
#include "psyqo/alloc.h"
#include "psyqo/application.hh"
#include "psyqo/coroutine.hh"
#include "psyqo/gpu.hh"
#include "psyqo/iso9660-parser.hh"
#include "snitch_all.hpp"

using namespace psyqo;

// Destroying a coroutine frees its frame, with the awaiter in it. What it was waiting for must not
// resume it, nor write into it, afterwards.

namespace {

// Never run: the timers only need the GPU object and root counter 1.
Application s_app;
GPU& gpu() { return s_app.gpu(); }

unsigned s_steps;

void waitHblanks(uint16_t count) {
    uint16_t start = COUNTERS[1].value;
    while (uint16_t(COUNTERS[1].value - start) < count);
}

void startTimers() {
    COUNTERS[1].mode = 0x100;
    gpu().pumpCallbacks();
    s_steps = 0;
}

// Stands in the frame of a coroutine, and says where that is. Its size keeps the frame out of the
// small gaps of the heap.
struct Here {
    Here() { s_address = reinterpret_cast<uintptr_t>(this); }
    ~Here() { s_address = 0; }
    uint8_t padding[1024];
    static inline uintptr_t s_address;
};

unsigned s_resumed;
void resumedAfterFree(void*) { s_resumed++; }

// Runs a coroutine up to its first co_await, destroys it, and takes the memory of its frame. That
// starts with the function which coroutine_handle::resume() calls.
class Destroyed {
  public:
    template <typename F>
    explicit Destroyed(F&& start) {
        uintptr_t frame;
        {
            auto coroutine = start();
            coroutine.resume();
            frame = Here::s_address;
        }
        s_resumed = 0;
        // The largest block that fits where the frame was.
        void* others[80];
        unsigned count = 0;
        for (m_size = 1600; m_size > sizeof(Here); m_size -= 8) {
            m_block = reinterpret_cast<uintptr_t*>(psyqo_malloc(m_size));
            if (frame - reinterpret_cast<uintptr_t>(m_block) < m_size) break;
            if (count == 80) break;
            others[count++] = m_block;
        }
        while (count) psyqo_free(others[--count]);
        for (unsigned i = 0; i < m_size / 4; i++) m_block[i] = reinterpret_cast<uintptr_t>(resumedAfterFree);
        CHECK(frame - reinterpret_cast<uintptr_t>(m_block) < m_size);
    }
    ~Destroyed() {
        unsigned changed = 0;
        for (unsigned i = 0; i < m_size / 4; i++) {
            if (m_block[i] != reinterpret_cast<uintptr_t>(resumedAfterFree)) changed++;
        }
        psyqo_free(m_block);
        CHECK(s_resumed == 0u);
        CHECK(changed == 0u);
    }

  private:
    size_t m_size;
    uintptr_t* m_block;
};

void pumpLater() {
    for (unsigned i = 0; i < 4; i++) {
        waitHblanks(4);
        gpu().pumpCallbacks();
    }
}

}  // namespace

// --- Timers ---

namespace {

Coroutine<> delayed() {
    Here here;
    s_steps++;
    co_await gpu().delay(2 * GPU::US_PER_HBLANK);
    s_steps++;
}

Coroutine<> waitingForChild() {
    co_await delayed();
    s_steps++;
}

}  // namespace

TEST_CASE("a coroutine resumes after its delay", "[coroutine]") {
    startTimers();
    auto coroutine = waitingForChild();
    coroutine.resume();
    CHECK(s_steps == 1u);
    pumpLater();
    CHECK(s_steps == 3u);
    CHECK(coroutine.done());
}

TEST_CASE("a coroutine destroyed during its delay does not resume", "[coroutine-delay]") {
    startTimers();
    {
        Destroyed destroyed(delayed);
        pumpLater();
    }
    CHECK(s_steps == 1u);
}

TEST_CASE("destroying a coroutine ends the delay of its child", "[coroutine-delay]") {
    startTimers();
    {
        Destroyed destroyed(waitingForChild);
        pumpLater();
    }
    CHECK(s_steps == 1u);
}

// --- Child coroutines ---

namespace {

Coroutine<> quick() {
    s_steps++;
    co_return;
}

Coroutine<unsigned> quickValue() {
    s_steps++;
    co_return 7;
}

Coroutine<> waitingForQuick() {
    Here here;
    co_await quick();
    s_steps++;
}

Coroutine<> waitingForValue() {
    Here here;
    unsigned value = co_await quickValue();
    s_steps += value;
}

}  // namespace

// The end of the child queues the resumption, so there is a moment where the child is over and the
// parent still waits.
TEST_CASE("a coroutine destroyed after the end of its child does not resume", "[coroutine-child]") {
    startTimers();
    {
        Destroyed destroyed(waitingForQuick);
        pumpLater();
    }
    CHECK(s_steps == 1u);
    {
        Destroyed destroyed(waitingForValue);
        pumpLater();
    }
    CHECK(s_steps == 2u);
}

TEST_CASE("a coroutine gets the value of its child", "[coroutine]") {
    startTimers();
    auto coroutine = waitingForValue();
    coroutine.resume();
    CHECK(s_steps == 1u);
    pumpLater();
    CHECK(s_steps == 8u);
    CHECK(coroutine.done());
}

// --- Reads from the disc ---

namespace {

constexpr uint32_t c_archive = 28;

struct Disc {
    FakeCDRom cdrom;
    ISO9660Parser parser{&cdrom};
    paths::CDRomLoader loader;
    paths::ArchiveManager archive;

    Disc() {
        cdrom.addFile("A.BIN;1", 20, 100);
        cdrom.addDirectory("DIR", 25);
        FakeCDRom::record(FakeCDRom::sector(25), "C.TXT;1", 7, 26, 3, false);
        uint32_t* index = reinterpret_cast<uint32_t*>(FakeCDRom::sector(c_archive));
        __builtin_memcpy(index, "PSX-ARC1", 8);
        index[2] = 1;
        index[4] = 1;  // The hash of its only file.
        index[6] = 6;
        index[7] = 1 | (1 << 19);
        parser.initialize([](bool) {});
        cdrom.m_later = true;
        s_steps = 0;
    }

    // Resumes the coroutine, destroys it while the drive works, and lets the drive finish.
    template <typename F>
    void destroyWhileReading(F&& start) {
        {
            Destroyed destroyed(start);
            cdrom.finish();
        }
        CHECK(s_steps == 0u);
    }

    void finish(Coroutine<>&& started) {
        auto coroutine = eastl::move(started);
        s_steps = 0;
        coroutine.resume();
        cdrom.finish();
        CHECK(s_steps == 1u);
        CHECK(coroutine.done());
    }
};

Coroutine<> readSector(Disc& disc, void* buffer) {
    Here here;
    bool success = co_await disc.cdrom.readSectorsForCoroutine(16, 1, buffer);
    if (success) s_steps++;
}

Coroutine<> initializeParser(Disc& disc) {
    Here here;
    bool success = co_await disc.parser.initialize();
    if (success) s_steps++;
}

Coroutine<> lookUp(Disc& disc, ISO9660Parser::DirEntry* entry) {
    Here here;
    bool success = co_await disc.parser.getDirentry("DIR/C.TXT;1", entry);
    if (success) s_steps++;
}

Coroutine<> walk(Disc& disc, unsigned* visited) {
    Here here;
    ISO9660Parser::DirEntry root;
    root.type = ISO9660Parser::DirEntry::DIRECTORY;
    root.LBA = FakeCDRom::c_root;
    root.size = 2048;
    bool success = co_await disc.parser.walkDirectory(root, [visited](eastl::string_view, const auto&) {
        (*visited)++;
        return false;
    });
    if (success) s_steps++;
}

Coroutine<> load(Disc& disc) {
    Here here;
    auto data = co_await disc.loader.readFile("A.BIN;1", disc.parser);
    if (data.size() == 100) s_steps++;
}

Coroutine<> openByName(Disc& disc) {
    Here here;
    co_await disc.archive.initialize("A.BIN;1", disc.parser);
    s_steps++;
}

Coroutine<> openByLBA(Disc& disc) {
    Here here;
    bool success = co_await disc.archive.initialize(c_archive, disc.cdrom);
    if (success) s_steps++;
}

Coroutine<> loadFromArchive(Disc& disc) {
    Here here;
    auto data = co_await disc.archive.readFile(uint64_t(1), disc.cdrom);
    if (data.size() == 6) s_steps++;
}

}  // namespace

TEST_CASE("a coroutine destroyed while CDRom reads does not resume", "[coroutine-read]") {
    Disc disc;
    alignas(4) static uint8_t buffer[2048];
    disc.destroyWhileReading([&]() { return readSector(disc, buffer); });
    // The read itself goes on to its end.
    CHECK(buffer[1] == 'C');
    disc.finish(readSector(disc, buffer));
}

TEST_CASE("a coroutine destroyed while ISO9660Parser initializes does not resume", "[coroutine-parser]") {
    Disc disc;
    disc.destroyWhileReading([&]() { return initializeParser(disc); });
    disc.finish(initializeParser(disc));
}

TEST_CASE("a coroutine destroyed while ISO9660Parser looks up a path does not resume", "[coroutine-lookup]") {
    Disc disc;
    // Often a local of the coroutine, so freed with it.
    ISO9660Parser::DirEntry entry;
    disc.destroyWhileReading([&]() { return lookUp(disc, &entry); });
    CHECK(entry.type == ISO9660Parser::DirEntry::INVALID);
    disc.finish(lookUp(disc, &entry));
    CHECK(entry.LBA == 26u);
}

TEST_CASE("a coroutine destroyed while ISO9660Parser walks a directory does not resume", "[coroutine-walk]") {
    Disc disc;
    unsigned visited = 0;
    disc.destroyWhileReading([&]() { return walk(disc, &visited); });
    CHECK(visited == 0u);
    disc.finish(walk(disc, &visited));
    CHECK(visited == 4u);
}

TEST_CASE("a coroutine destroyed while CDRomLoader reads does not resume", "[coroutine-loader]") {
    Disc disc;
    disc.destroyWhileReading([&]() { return load(disc); });
    disc.finish(load(disc));
}

TEST_CASE("a coroutine destroyed while ArchiveManager reads does not resume", "[coroutine-archive]") {
    Disc disc;
    disc.destroyWhileReading([&]() { return openByName(disc); });
    disc.destroyWhileReading([&]() { return openByLBA(disc); });
    disc.finish(openByLBA(disc));
    s_steps = 0;
    disc.destroyWhileReading([&]() { return loadFromArchive(disc); });
    disc.finish(loadFromArchive(disc));
}
