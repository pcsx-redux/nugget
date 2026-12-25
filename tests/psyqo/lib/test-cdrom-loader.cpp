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

// CDRomLoader against a disc in RAM.

#include "aborts.hh"
#include "fake-cdrom.hh"
#include "psyqo-paths/cdrom-loader.hh"
#include "snitch_all.hpp"

using psyqo::Buffer;
using psyqo::ISO9660Parser;
using psyqo::paths::CDRomLoader;

namespace {

struct Disc {
    FakeCDRom cdrom;
    ISO9660Parser parser{&cdrom};
    CDRomLoader loader;
    Disc() {
        cdrom.addFile("A.TXT;1", 20, 5);
        cdrom.addFile("B.TXT;1", 21, 8192);
        cdrom.addDirectory("DIR", 25);
        FakeCDRom::record(FakeCDRom::sector(25), "C.TXT;1", 7, 26, 3, false);
        __builtin_memcpy(FakeCDRom::sector(26), "sub", 3);
        __builtin_memcpy(FakeCDRom::sector(20), "hello", 5);
        __builtin_memset(FakeCDRom::sector(21), 0x42, 8192);
    }
};

}  // namespace

TEST_CASE("CDRomLoader reads a file", "[cdrom-loader]") {
    Disc d;
    unsigned calls = 0;
    d.loader.readFile("A.TXT;1", d.parser, [&](Buffer<uint8_t>&& data) {
        calls++;
        CHECK(data.size() == 5);
        CHECK(__builtin_memcmp(data.data(), "hello", 5) == 0);
    });
    CHECK(calls == 1);
}

TEST_CASE("CDRomLoader gives an empty buffer for a file that is not there", "[cdrom-loader]") {
    Disc d;
    unsigned calls = 0;
    d.loader.readFile("A.TXT;1", d.parser, [&](Buffer<uint8_t>&&) { calls++; });
    d.loader.readFile("NOPE.TXT;1", d.parser, [&](Buffer<uint8_t>&& data) {
        calls++;
        CHECK(data.size() == 0);
    });
    CHECK(calls == 2);
}

TEST_CASE("CDRomLoader: scheduling a file that is not there fails the queue", "[cdrom-loader]") {
    Disc d;
    bool resolved = false, rejected = false;
    psyqo::TaskQueue queue;
    queue.startWith(d.loader.scheduleReadFile("NOPE.TXT;1", d.parser))
        .then([&](auto task) {
            resolved = true;
            task->resolve();
        })
        .butCatch([&](auto) { rejected = true; });
    queue.run();
    CHECK_FALSE(resolved);
    CHECK(rejected);
}

TEST_CASE("CDRomLoader: the buffer of a scheduled read is not used by the next one", "[cdrom-loader]") {
    Disc d;
    alignas(4) static uint8_t memory[8192];
    __builtin_memset(memory, 0, sizeof(memory));
    d.loader.setBuffer(Buffer<uint8_t>(memory, 2048));
    psyqo::TaskQueue queue;
    queue.startWith(d.loader.scheduleReadFile("A.TXT;1", d.parser));
    queue.run();
    CHECK(__builtin_memcmp(memory, "hello", 5) == 0);

    bool ownBuffer = false;
    d.loader.readFile("B.TXT;1", d.parser, [&](Buffer<uint8_t>&& data) {
        ownBuffer = data.data() != memory;
        CHECK(data.size() == 8192);
        CHECK(data[8191] == 0x42);
    });
    CHECK(ownBuffer);
    CHECK(memory[2048] == 0);
}

TEST_CASE("CDRomLoader: a queue with a scheduled read runs again", "[cdrom-loader]") {
    Disc d;
    alignas(4) static uint8_t memory[2048];
    d.loader.setBuffer(Buffer<uint8_t>(memory, sizeof(memory)));
    unsigned resolved = 0, rejected = 0;
    psyqo::TaskQueue queue;
    queue.startWith(d.loader.scheduleReadFile("DIR/C.TXT;1", d.parser))
        .then([&](auto task) {
            resolved++;
            task->resolve();
        })
        .butCatch([&](auto) { rejected++; });
    // The second of these runs fails, and does not stand in the way of the third.
    for (unsigned run = 0; run < 3; run++) {
        __builtin_memset(memory, 0, sizeof(memory));
        d.cdrom.m_failAt = run == 1 ? 26 : 0;
        queue.run();
        if (run != 1) CHECK(__builtin_memcmp(memory, "sub", 3) == 0);
    }
    CHECK(resolved == 2);
    CHECK(rejected == 1);
}

TEST_CASE("CDRomLoader: an owned buffer lives on after a scheduled read", "[cdrom-loader]") {
    Disc d;
    Buffer<uint8_t> buffer(2048);
    const uint8_t* const memory = buffer.data();
    d.loader.setBuffer(eastl::move(buffer));
    bool intact = false;
    psyqo::TaskQueue queue;
    queue.startWith(d.loader.scheduleReadFile("A.TXT;1", d.parser)).then([&](auto task) {
        // This would get the memory of a freed one.
        Buffer<uint8_t> other(2048);
        __builtin_memset(other.data(), 0xee, 2048);
        intact = __builtin_memcmp(memory, "hello", 5) == 0;
        task->resolve();
    });
    queue.run();
    CHECK(intact);
}

TEST_CASE("CDRomLoader: the callback can start the next read", "[cdrom-loader]") {
    Disc d;
    d.cdrom.m_later = true;
    unsigned calls = 0;
    d.loader.readFile("A.TXT;1", d.parser, [&](Buffer<uint8_t>&& first) {
        calls++;
        CHECK(first.size() == 5);
        d.loader.readFile("NOPE.TXT;1", d.parser, [&](Buffer<uint8_t>&& second) {
            calls++;
            CHECK(second.size() == 0);
            d.loader.readFile("B.TXT;1", d.parser, [&](Buffer<uint8_t>&& third) {
                calls++;
                CHECK(third.size() == 8192);
            });
        });
    });
    d.cdrom.finish();
    CHECK(calls == 3);
}

TEST_CASE("CDRomLoader: the callback can run a queue with the next read", "[cdrom-loader]") {
    Disc d;
    d.cdrom.m_later = true;
    alignas(4) static uint8_t memory[8192];
    __builtin_memset(memory, 0, sizeof(memory));
    unsigned resolved = 0, finished = 0;
    bool there = false;
    psyqo::TaskQueue queue;
    d.loader.readFile("A.TXT;1", d.parser, [&](Buffer<uint8_t>&&) {
        d.loader.setBuffer(Buffer<uint8_t>(memory, sizeof(memory)));
        queue.startWith(d.loader.scheduleReadFile("B.TXT;1", d.parser))
            .then([&](auto task) {
                resolved++;
                there = memory[8191] == 0x42;
                task->resolve();
            })
            .finally([&](auto) { finished++; });
        queue.run();
    });
    d.cdrom.finish();
    CHECK(resolved == 1);
    CHECK(finished == 1);
    CHECK(there);
}

TEST_CASE("CDRomLoader cannot be destroyed in the middle of a read", "[cdrom-loader][destroyed]") {
    static Disc d;
    alignas(CDRomLoader) static uint8_t storage[sizeof(CDRomLoader)];
    static CDRomLoader* loader;
    loader = new (storage) CDRomLoader();
    d.cdrom.m_later = true;
    loader->readFile("A.TXT;1", d.parser, [](Buffer<uint8_t>&&) {});
    const bool refused = aborts([]() { loader->~CDRomLoader(); });
    CHECK(refused);
}
