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

#include "psyqo/iso9660-parser.hh"
#include "snitch_all.hpp"

using psyqo::ISO9660Parser;
using psyqo::TaskQueue;

namespace {

// A drive that answers at once, with a volume descriptor, a root directory holding
// FIRST;1, SECOND;1 and SUB, and SUB holding INNER;1.
class SmallDisc final : public psyqo::CDRom {
  public:
    SmallDisc() {
        __builtin_memset(s_sectors, 0, sizeof(s_sectors));
        __builtin_memcpy(s_sectors[0], "\1CD001\1", 8);
        record(s_sectors[0] + 156, "", 18, 2048, true);
        uint8_t* root = s_sectors[2];
        root = record(root, "FIRST;1", 100, 1000, false);
        root = record(root, "SECOND;1", 200, 2000, false);
        record(root, "SUB", 19, 2048, true);
        record(s_sectors[3], "INNER;1", 300, 3000, false);
    }

    void readSectors(uint32_t sector, uint32_t count, void* buffer, eastl::function<void(bool)>&& callback) override {
        const bool present = (sector >= 16) && (sector + count <= 20);
        if (present) __builtin_memcpy(buffer, s_sectors[sector - 16], count * 2048);
        callback(present);
    }

  private:
    static uint8_t* record(uint8_t* d, const char* name, uint32_t lba, uint32_t size, bool directory) {
        uint32_t len = __builtin_strlen(name);
        // The root's own record has a name of one zero byte.
        if (len == 0) len = 1;
        d[0] = (33 + len + 1) & ~1;
        __builtin_memcpy(d + 2, &lba, 4);
        __builtin_memcpy(d + 10, &size, 4);
        d[25] = directory ? 2 : 0;
        d[32] = len;
        __builtin_memcpy(d + 33, name, len);
        return d + d[0];
    }

    alignas(4) static inline uint8_t s_sectors[4][2048];
};

}  // namespace

TEST_CASE("ISO9660Parser: each scheduled lookup keeps its own path and entry", "[iso9660]") {
    SmallDisc disc;
    ISO9660Parser parser(&disc);
    ISO9660Parser::DirEntry first, second;
    TaskQueue queue;
    queue.startWith(parser.scheduleInitialize())
        .then(parser.scheduleGetDirentry("FIRST;1", &first))
        .then(parser.scheduleGetDirentry("SECOND;1", &second));
    queue.run();
    CHECK(first.type == ISO9660Parser::DirEntry::FILE);
    CHECK(first.LBA == 100);
    CHECK(first.size == 1000);
    CHECK(second.type == ISO9660Parser::DirEntry::FILE);
    CHECK(second.LBA == 200);
    CHECK(second.size == 2000);
}

TEST_CASE("ISO9660Parser: a scheduled lookup finds the same file in every run", "[iso9660]") {
    SmallDisc disc;
    ISO9660Parser parser(&disc);
    ISO9660Parser::DirEntry entry;
    TaskQueue queue;
    queue.startWith(parser.scheduleInitialize()).then(parser.scheduleGetDirentry("SUB/INNER;1", &entry));
    queue.run();
    CHECK(entry.type == ISO9660Parser::DirEntry::FILE);
    CHECK(entry.LBA == 300);
    entry = {};
    queue.run();
    CHECK(entry.type == ISO9660Parser::DirEntry::FILE);
    CHECK(entry.LBA == 300);
}

TEST_CASE("ISO9660Parser finds the root as / after a lookup in a folder", "[iso9660]") {
    SmallDisc cdrom;
    ISO9660Parser parser(&cdrom);
    parser.initialize([](bool success) { REQUIRE(success); });
    auto lookup = [&](const char* path) {
        ISO9660Parser::DirEntry entry;
        parser.getDirentry(path, &entry, [](bool success) { CHECK(success); });
        return entry;
    };
    CHECK(lookup("SUB/INNER;1").LBA == 300u);
    auto root = lookup("/");
    CHECK(root.type == ISO9660Parser::DirEntry::DIRECTORY);
    CHECK(root.LBA == 18u);
    auto inner = lookup("SUB/INNER;1");
    CHECK(inner.type == ISO9660Parser::DirEntry::FILE);
    CHECK(inner.LBA == 300u);
}
