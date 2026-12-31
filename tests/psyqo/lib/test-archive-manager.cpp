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

// ArchiveManager against an archive in RAM, laid out by hand from the format
// description in psyqo-paths/tools/mkarchive.lua.

#include "aborts.hh"
#include "fake-cdrom.hh"
#include "psyqo-paths/archive-manager.hh"
#include "snitch_all.hpp"

using psyqo::Buffer;
using psyqo::ISO9660Parser;
using psyqo::paths::ArchiveManager;

namespace {

constexpr uint32_t c_archive = 30;

struct Disc {
    FakeCDRom cdrom;
    ISO9660Parser parser{&cdrom};
    ArchiveManager archive;
    // An index of one sector, then "raw" and "packed", a sector each.
    // base is the LBA the index counts from: the archive, or 0 for the
    // start of the disc.
    Disc(uint32_t base = c_archive) {
        const uint32_t start = c_archive - base;
        cdrom.addFile("TEST.ARC;1", c_archive, 3 * 2048);
        uint32_t* index = reinterpret_cast<uint32_t*>(FakeCDRom::sector(c_archive));
        __builtin_memcpy(index, "PSX-ARC1", 8);
        index[2] = 2;
        index[3] = 3;
        // A whole LZ4 block: its last sequence, four literals.
        const uint8_t lz4[] = {0x40, 'a', 'b', 'c', 'd'};
        const uint32_t padding = 2048 - sizeof(lz4);
        const uint64_t raw = djb::hash<uint64_t>("raw");
        const uint64_t packed = djb::hash<uint64_t>("packed");
        const bool rawFirst = raw < packed;
        entry(index + (rawFirst ? 4 : 8), raw, 6, 0, start + 1, 0);
        entry(index + (rawFirst ? 8 : 4), packed, 4, padding, start + 2, 2);
        __builtin_memcpy(FakeCDRom::sector(c_archive + 1), "stored", 6);
        __builtin_memcpy(FakeCDRom::sector(c_archive + 2) + padding, lz4, sizeof(lz4));
    }
    static void entry(uint32_t* out, uint64_t hash, uint32_t size, uint32_t padding, uint32_t offset, uint32_t method) {
        out[0] = hash;
        out[1] = hash >> 32;
        out[2] = size | (padding << 21);
        out[3] = offset | (1 << 19) | (method << 29);
    }
    // What the callback was given, or -1 without one.
    int initialize(const char* name) {
        int result = -1;
        archive.initialize(name, parser, [&](bool success) { result = success; });
        return result;
    }
    int initialize(uint32_t lba) {
        int result = -1;
        archive.initialize(lba, cdrom, [&](bool success) { result = success; });
        return result;
    }
};

}  // namespace

// First, since the cases below register a decompressor.
TEST_CASE("ArchiveManager gives an empty buffer for a method without decompressor", "[archive]") {
    Disc d;
    REQUIRE(d.initialize("TEST.ARC;1") == 1);
    unsigned calls = 0;
    d.archive.readFile("packed", d.cdrom, [&](Buffer<uint8_t>&& data) {
        calls++;
        CHECK(data.size() == 0);
    });
    CHECK(calls == 1);
}

TEST_CASE("ArchiveManager reads stored and compressed files", "[archive]") {
    Disc d;
    ArchiveManager::registerLZ4Decompressor();
    REQUIRE(d.initialize("TEST.ARC;1") == 1);
    unsigned calls = 0;
    d.archive.readFile("raw", d.cdrom, [&](Buffer<uint8_t>&& data) {
        calls++;
        REQUIRE(data.size() == 6);
        CHECK(__builtin_memcmp(data.data(), "stored", 6) == 0);
    });
    d.archive.readFile("packed", d.cdrom, [&](Buffer<uint8_t>&& data) {
        calls++;
        REQUIRE(data.size() == 4);
        CHECK(__builtin_memcmp(data.data(), "abcd", 4) == 0);
    });
    d.archive.readFile("missing", d.cdrom, [&](Buffer<uint8_t>&& data) {
        calls++;
        CHECK(data.size() == 0);
    });
    CHECK(calls == 3);
}

TEST_CASE("ArchiveManager initialized from an LBA reads from there", "[archive]") {
    Disc d;
    REQUIRE(d.initialize(c_archive) == 1);
    CHECK(d.archive.getIndexEntrySectorStart(d.archive.getIndexEntry("raw")) == c_archive + 1);
    unsigned calls = 0;
    d.archive.readFile("raw", d.cdrom, [&](Buffer<uint8_t>&&) { calls++; });
    CHECK(calls == 1);
    CHECK(d.cdrom.m_lastLBA == c_archive + 1);
}

TEST_CASE("ArchiveManager reads the archive of the authoring tool", "[archive]") {
    Disc d(0);
    REQUIRE(d.initialize(c_archive) == 1);
    CHECK(d.archive.getIndexEntrySectorStart(d.archive.getIndexEntry("raw")) == c_archive + 1);
    d.archive.readFile("raw", d.cdrom, [&](Buffer<uint8_t>&& data) {
        REQUIRE(data.size() == 6);
        CHECK(__builtin_memcmp(data.data(), "stored", 6) == 0);
    });
    CHECK(d.cdrom.m_lastLBA == c_archive + 1);
}

TEST_CASE("ArchiveManager: an archive that is not there fails to initialize", "[archive]") {
    Disc d;
    CHECK(d.initialize("TEST.ARC;1") == 1);
    CHECK(d.initialize("GONE.ARC;1") == 0);
}

TEST_CASE("ArchiveManager has no entries after a failed initialization", "[archive]") {
    Disc d;
    CHECK(d.initialize(c_archive) == 1);
    CHECK(d.initialize(c_archive + 1) == 0);
    CHECK(d.archive.getFirstIndexEntry() == nullptr);
    CHECK(d.archive.getIndexEntry("raw") == nullptr);
}

TEST_CASE("ArchiveManager: scheduling a file that is not there fails the queue", "[archive]") {
    Disc d;
    REQUIRE(d.initialize("TEST.ARC;1") == 1);
    bool resolved = false;
    unsigned rejected = 0;
    psyqo::TaskQueue queue;
    queue.startWith(d.archive.scheduleReadFile("missing", d.cdrom))
        .then([&](auto task) {
            resolved = true;
            task->resolve();
        })
        .butCatch([&](auto) { rejected++; });
    queue.run();
    CHECK_FALSE(resolved);
    CHECK(rejected == 1);
    CHECK_FALSE(queue.isRunning());
}

TEST_CASE("ArchiveManager: the buffer of a scheduled read is not used by the next one", "[archive]") {
    Disc d;
    REQUIRE(d.initialize("TEST.ARC;1") == 1);
    alignas(4) static uint8_t memory[2048];
    d.archive.setBuffer(Buffer<uint8_t>(memory, sizeof(memory)));
    psyqo::TaskQueue queue;
    queue.startWith(d.archive.scheduleReadFile("raw", d.cdrom));
    queue.run();
    CHECK(__builtin_memcmp(memory, "stored", 6) == 0);
    bool ownBuffer = false;
    d.archive.readFile("raw", d.cdrom, [&](Buffer<uint8_t>&& data) { ownBuffer = data.data() != memory; });
    CHECK(ownBuffer);
}

TEST_CASE("ArchiveManager: a queue with a scheduled read runs again", "[archive]") {
    Disc d;
    ArchiveManager::registerLZ4Decompressor();
    REQUIRE(d.initialize("TEST.ARC;1") == 1);
    Buffer<uint8_t> buffer(2048);
    uint8_t* const memory = buffer.data();
    d.archive.setBuffer(eastl::move(buffer));
    unsigned resolved = 0, rejected = 0;
    psyqo::TaskQueue queue;
    queue.startWith(d.archive.scheduleReadFile("packed", d.cdrom))
        .then([&](auto task) {
            resolved++;
            task->resolve();
        })
        .butCatch([&](auto) { rejected++; });
    // The second of these runs fails, and does not stand in the way of the third.
    for (unsigned run = 0; run < 3; run++) {
        __builtin_memset(memory, 0, 2048);
        d.cdrom.m_failAt = run == 1 ? c_archive + 2 : 0;
        queue.run();
        if (run != 1) CHECK(__builtin_memcmp(memory, "abcd", 4) == 0);
    }
    CHECK(resolved == 2);
    CHECK(rejected == 1);
}

TEST_CASE("ArchiveManager: a queue with a scheduled initialization runs again", "[archive]") {
    Disc d;
    unsigned resolved = 0;
    psyqo::TaskQueue queue;
    queue.startWith(d.archive.scheduleInitialize("TEST.ARC;1", d.parser)).then([&](auto task) {
        resolved++;
        task->resolve();
    });
    for (unsigned run = 0; run < 3; run++) {
        d.cdrom.m_failAt = run == 1 ? c_archive : 0;
        queue.run();
        CHECK((d.archive.getIndexEntry("raw") != nullptr) == (run != 1));
    }
    CHECK(resolved == 2);
}

TEST_CASE("ArchiveManager: the callback of initialize can run a queue with a read", "[archive]") {
    Disc d;
    ArchiveManager::registerLZ4Decompressor();
    d.cdrom.m_later = true;
    alignas(4) static uint8_t memory[2048];
    __builtin_memset(memory, 0, sizeof(memory));
    unsigned resolved = 0;
    bool there = false;
    psyqo::TaskQueue queue;
    d.archive.initialize("TEST.ARC;1", d.parser, [&](bool success) {
        REQUIRE(success);
        d.archive.setBuffer(Buffer<uint8_t>(memory, sizeof(memory)));
        queue.startWith(d.archive.scheduleReadFile("packed", d.cdrom)).then([&](auto task) {
            resolved++;
            there = __builtin_memcmp(memory, "abcd", 4) == 0;
            task->resolve();
        });
        queue.run();
    });
    d.cdrom.finish();
    CHECK(resolved == 1);
    CHECK(there);
}

TEST_CASE("ArchiveManager can be initialized again from its own callback", "[archive]") {
    Disc d;
    d.cdrom.m_failAt = c_archive;
    unsigned failures = 0, successes = 0;
    d.archive.initialize("TEST.ARC;1", d.parser, [&](bool success) {
        if (success) return;
        failures++;
        d.cdrom.m_failAt = 0;
        d.archive.initialize("TEST.ARC;1", d.parser, [&](bool again) { again ? successes++ : failures++; });
    });
    CHECK(failures == 1);
    CHECK(successes == 1);
}

TEST_CASE("ArchiveManager has no entries before initialization", "[archive]") {
    ArchiveManager archive;
    CHECK(archive.getFirstIndexEntry() == nullptr);
    CHECK(archive.getIndexEntry("raw") == nullptr);
    CHECK(archive.getIndexEntry(uint64_t(5)) == nullptr);
}

TEST_CASE("ArchiveManager: one queue initializes it and reads two files", "[archive]") {
    static Disc d;
    ArchiveManager::registerLZ4Decompressor();
    alignas(4) static uint8_t first[2048];
    alignas(4) static uint8_t second[2048];
    static psyqo::TaskQueue queue;
    static bool good[2];
    static unsigned rejected;
    const bool refused = aborts([]() {
        queue.startWith(d.archive.scheduleInitialize("TEST.ARC;1", d.parser))
            .then([](auto task) {
                d.archive.setBuffer(Buffer<uint8_t>(first, sizeof(first)));
                task->resolve();
            })
            .then(d.archive.scheduleReadFile("raw", d.cdrom))
            .then([](auto task) {
                good[0] = __builtin_memcmp(first, "stored", 6) == 0;
                d.archive.setBuffer(Buffer<uint8_t>(second, sizeof(second)));
                task->resolve();
            })
            .then(d.archive.scheduleReadFile(eastl::string_view("packed"), d.cdrom))
            .then([](auto task) {
                good[1] = __builtin_memcmp(second, "abcd", 4) == 0;
                task->resolve();
            })
            .butCatch([](auto) { rejected++; });
    });
    REQUIRE_FALSE(refused);
    // The first of these runs does not get past the initialization.
    for (unsigned run = 0; run < 3; run++) {
        good[0] = good[1] = false;
        rejected = 0;
        __builtin_memset(first, 0, sizeof(first));
        __builtin_memset(second, 0, sizeof(second));
        d.cdrom.m_failAt = run == 0 ? c_archive : 0;
        queue.run();
        CHECK(rejected == (run == 0 ? 1u : 0u));
        CHECK(good[0] == (run != 0));
        CHECK(good[1] == (run != 0));
    }
}

TEST_CASE("ArchiveManager can be used again after a queue that failed before its turn", "[archive]") {
    static Disc d;
    static psyqo::TaskQueue queue;
    static unsigned resolved;
    auto build = []() {
        queue.startWith([](auto task) { task->reject(); }).then(d.archive.scheduleInitialize("TEST.ARC;1", d.parser));
    };
    build();
    queue.run();
    bool refused = aborts(build);
    REQUIRE_FALSE(refused);
    REQUIRE(d.initialize("TEST.ARC;1") == 1);
    refused = aborts(
        []() { queue.startWith([](auto task) { task->reject(); }).then(d.archive.scheduleReadFile("raw", d.cdrom)); });
    REQUIRE_FALSE(refused);
    queue.run();
    refused = aborts([]() {
        queue.startWith(d.archive.scheduleReadFile("raw", d.cdrom)).then([](auto task) {
            resolved++;
            task->resolve();
        });
    });
    REQUIRE_FALSE(refused);
    queue.run();
    CHECK(resolved == 1);
}

TEST_CASE("ArchiveManager reads nothing that does not fit in the heap", "[archive]") {
    Disc d;
    uint32_t* index = reinterpret_cast<uint32_t*>(FakeCDRom::sector(c_archive));
    const uint32_t files = index[2];
    // An index of 2 MB.
    index[2] = 0x20000;
    CHECK(d.initialize("TEST.ARC;1") == 0);
    CHECK(d.cdrom.m_nullReads == 0);
    index[2] = files;
    REQUIRE(d.initialize("TEST.ARC;1") == 1);
    // A compressed file takes its decompressed size, 2 MB less a byte here.
    ArchiveManager::registerLZ4Decompressor();
    ArchiveManager::IndexEntry entry = *d.archive.getIndexEntry("packed");
    entry.asArray[2] |= 0x1fffff;
    d.cdrom.m_lastLBA = 0;
    size_t size = 1;
    // This drive would write to where the end of the buffer would be with a start of 0.
    d.cdrom.m_failAt = c_archive + 2;
    d.archive.readFile(&entry, d.cdrom, [&](Buffer<uint8_t>&& data) { size = data.size(); });
    CHECK(size == 0);
    CHECK(d.cdrom.m_lastLBA == 0);
}

TEST_CASE("ArchiveManager leaves alone what is behind a buffer that is too small", "[archive]") {
    Disc d;
    ArchiveManager::registerLZ4Decompressor();
    REQUIRE(d.initialize("TEST.ARC;1") == 1);
    alignas(4) static uint8_t memory[2048];
    for (const char* name : {"raw", "packed"}) {
        __builtin_memset(memory, 0x11, sizeof(memory));
        size_t size = 1;
        d.archive.setBuffer(Buffer<uint8_t>(memory, 1024));
        d.archive.readFile(eastl::string_view(name), d.cdrom, [&](Buffer<uint8_t>&& data) { size = data.size(); });
        CHECK(size == 0);
        CHECK(memory[1024] == 0x11);
        CHECK(memory[2047] == 0x11);
    }
}

TEST_CASE("ArchiveManager cannot be destroyed in the middle of a read", "[archive][destroyed]") {
    static Disc d;
    alignas(ArchiveManager) static uint8_t storage[sizeof(ArchiveManager)];
    static ArchiveManager* archive;
    archive = new (storage) ArchiveManager();
    d.cdrom.m_later = true;
    archive->initialize(c_archive, d.cdrom, [](bool) {});
    const bool refused = aborts([]() { archive->~ArchiveManager(); });
    CHECK(refused);
}

// Last: a manager that lost its callback stays busy, and the next initialize() aborts.
TEST_CASE("ArchiveManager calls back once when the disc cannot be read", "[archive]") {
    Disc d;
    unsigned calls = 0;
    bool result = true;
    // The volume descriptor, the root directory, and the archive's index.
    for (uint32_t sector : {uint32_t(16), FakeCDRom::c_root, c_archive}) {
        d.cdrom.m_failAt = sector;
        calls = 0;
        result = true;
        d.archive.initialize("TEST.ARC;1", d.parser, [&](bool success) {
            calls++;
            result = success;
        });
        CHECK(calls == 1);
        CHECK_FALSE(result);
    }
    d.cdrom.m_failAt = 0;
    CHECK(d.initialize("TEST.ARC;1") == 1);
}
