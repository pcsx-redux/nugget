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

// MemoryCardFileSystem over a card in RAM. The two MemoryCard functions the
// filesystem calls are defined here, so the linker never takes the driver.
//
// Each case replaces or deletes a file and records every frame written. It
// then replays the frames one at a time onto the original card, which is what
// a card pulled after that many writes holds, and reads it with a new
// filesystem object.

#include "psyqo/memory-card-filesystem.hh"
#include "snitch_all.hpp"

using FS = psyqo::MemoryCardFileSystem;
using MC = psyqo::MemoryCard;
using Error = MC::Error;

namespace {

constexpr MC::Port kPort = MC::Port::Port0;
constexpr uint32_t kMaxBlocks = 3;
constexpr uint32_t kMaxLog = 256;
constexpr const char kFile[] = "FILE";

struct Write {
    uint16_t sector;
    uint8_t bytes[128];
};

MC s_driver;
alignas(4) uint8_t s_card[1024][128];
alignas(4) uint8_t s_before[1024][128];
Write s_log[kMaxLog];
uint32_t s_logLen;
bool s_logging;
uint32_t s_budget = ~0u;  // writes left before the card is pulled

eastl::function<void(Error)> s_pending;
Error s_pendingError;
bool s_done;
Error s_error;

alignas(4) uint32_t s_payload[kMaxBlocks * 2048];

// A file of n blocks with one icon frame, filled to the last byte.
constexpr uint32_t payloadSize(uint32_t blocks) { return blocks * 8192 - 256; }

FS::Icon s_icon = {.frameCount = 1, .clut = {}, .pixels = {}};

void completed(Error e) {
    s_error = e;
    s_done = true;
}

Error wait() {
    while (!s_done) {
        auto callback = eastl::move(s_pending);
        s_pending = nullptr;
        callback(s_pendingError);
    }
    s_done = false;
    return s_error;
}

Error format() {
    FS fs{*reinterpret_cast<MC*>(s_card)};
    fs.format(kPort, completed);
    return wait();
}

// Every word of the payload holds the seed and its own position.
Error write(const char* name, uint32_t blocks, uint8_t seed) {
    FS fs{*reinterpret_cast<MC*>(s_card)};
    uint32_t len = payloadSize(blocks);
    if (blocks <= kMaxBlocks) {
        for (uint32_t i = 0; i < len / 4; i++) s_payload[i] = (seed << 24) | i;
    }
    s_icon.clut[0] = seed;
    fs.writeFile(kPort, name, "T", s_icon, s_payload, len, completed);
    return wait();
}

Error remove(const char* name) {
    FS fs{*reinterpret_cast<MC*>(s_card)};
    fs.deleteFile(kPort, name, completed);
    return wait();
}

constexpr int kNoFile = 0;
constexpr int kBroken = -1;

// The seed of the version the card holds, if title, length and every byte of
// it agree.
int read(const char* name) {
    FS fs{*reinterpret_cast<MC*>(s_card)};
    uint32_t len = 0;
    static FS::FileInfo info;
    fs.readFile(kPort, name, s_payload, sizeof(s_payload), &len, completed);
    Error e = wait();
    if (e == Error::FileNotFound) return kNoFile;
    if (e != Error::OK || len < payloadSize(1)) return kBroken;
    uint32_t seed = s_payload[0] >> 24;
    for (uint32_t i = 0; i < len / 4; i++) {
        if (s_payload[i] != ((seed << 24) | i)) return kBroken;
    }
    fs.readFileInfo(kPort, name, &info, completed);
    if (wait() != Error::OK || info.icon.clut[0] != seed) return kBroken;
    return seed;
}

uint32_t freeBlocks() {
    FS fs{*reinterpret_cast<MC*>(s_card)};
    uint32_t count = 0;
    fs.getFreeBlockCount(kPort, &count, completed);
    wait();
    return count;
}

uint32_t listed() {
    FS fs{*reinterpret_cast<MC*>(s_card)};
    uint32_t count = 0;
    fs.listFiles(kPort, nullptr, 0, &count, completed);
    wait();
    return count;
}

const char* filler(unsigned n) {
    static char name[4] = "F00";
    name[1] = '0' + n / 10;
    name[2] = '0' + n % 10;
    return name;
}

// One-block files F<from>..F<to>, each with its number as the seed.
void fill(unsigned from, unsigned to) {
    for (unsigned n = from; n <= to; n++) write(filler(n), 1, n);
}

unsigned nextOf(unsigned block) { return s_card[block][8] | (s_card[block][9] << 8); }

// The block the card's directory names as a file's head, or 0.
unsigned headOf(const char* name) {
    for (unsigned b = 1; b <= 15; b++) {
        if (s_card[b][0] != 0x51) continue;
        const char* cardName = reinterpret_cast<const char*>(&s_card[b][0x0a]);
        bool match = true;
        for (unsigned i = 0; i < 20; i++) {
            if (cardName[i] != name[i]) {
                match = false;
                break;
            }
            if (name[i] == '\0') break;
        }
        if (match) return b;
    }
    return 0;
}

// Walks a file's on-card chain by its directory links.
struct Chain {
    unsigned length = 0;
    bool ascends = false;  // every link goes to a higher block, ending at 0xffff
    unsigned low = 16;
    unsigned high = 0;
};
Chain chainOf(const char* name) {
    Chain c;
    unsigned block = headOf(name);
    unsigned prev = 0;
    while (block >= 1 && block <= 15 && c.length < 16) {
        if (c.length && block <= prev) return c;  // not strictly ascending, or a loop
        if (block < c.low) c.low = block;
        if (block > c.high) c.high = block;
        c.length++;
        prev = block;
        unsigned next = nextOf(block);
        if (next == 0xffff) {
            c.ascends = true;
            return c;
        }
        block = next + 1;
    }
    return c;
}

// The kernel, when it reads a card, frees the whole chain of a deleted file if
// one of its blocks is in use again. Whether that would hit a file.
bool kernelWouldFreeAFile() {
    uint32_t live = 0;
    for (unsigned pass = 0; pass < 2; pass++) {
        for (unsigned head = 1; head <= 15; head++) {
            if (s_card[head][0] != (pass ? 0xa1 : 0x51)) continue;
            unsigned block = head;
            for (unsigned n = 0; n < 15 && block >= 1 && block <= 15; n++) {
                if (pass && (live & (1 << block))) return true;
                if (!pass) live |= 1 << block;
                block = nextOf(block) + 1;
            }
        }
    }
    return false;
}

constexpr uint8_t kOld = 0x81;
constexpr uint8_t kNew = 0x82;
constexpr uint8_t kNext = 0x83;

struct Sweep {
    Error error = Error::OK;
    unsigned writes = 0;
    unsigned firstWithTwo = 0;  // the first cut that leaves two entries
    // How many cut points leave each of these behind.
    unsigned broken = 0;
    unsigned missing = 0;
    unsigned backwards = 0;  // the old file again, after a later state
    unsigned kernel = 0;
    unsigned retry = 0;  // a save after the cut did not leave one good file
    bool startsOld = false;
    bool endsNew = false;
};

void apply(uint32_t n) { __builtin_memcpy(s_card[s_log[n].sector], s_log[n].bytes, 128); }

void cutAfter(uint32_t n) {
    __builtin_memcpy(s_card, s_before, sizeof(s_card));
    for (uint32_t i = 0; i < n; i++) apply(i);
}

// Runs an operation on FILE and visits every cut point. The card is left as the
// whole operation leaves it.
template <typename Op>
Sweep sweep(uint8_t before, uint8_t after, Op&& op) {
    Sweep r;
    __builtin_memcpy(s_before, s_card, sizeof(s_card));
    const uint32_t files = listed();
    s_logLen = 0;
    s_logging = true;
    r.error = op();
    s_logging = false;
    r.writes = s_logLen;
    if (s_logLen > kMaxLog) {
        r.broken = ~0u;
        return r;
    }

    __builtin_memcpy(s_card, s_before, sizeof(s_card));
    int last = before;
    for (uint32_t n = 0; n <= r.writes; n++) {
        if (n) apply(n - 1);
        int now = read(kFile);
        if (n == 0) r.startsOld = now == before;
        if (n == r.writes) r.endsNew = now == after;
        if (now != before && now != after && now != kNoFile) r.broken++;
        if (now == kNoFile && after != kNoFile) r.missing++;
        if (now == before && last != before) r.backwards++;
        last = now;
        if (kernelWouldFreeAFile()) r.kernel++;
        if (!r.firstWithTwo && listed() > files) r.firstWithTwo = n;
    }

    // Saving again after a cut, for the cuts next to a directory write.
    const uint32_t others = files - 1;
    for (uint32_t n = 1; n <= r.writes; n++) {
        if (s_log[n - 1].sector > 15 && (n == r.writes || s_log[n].sector > 15)) continue;
        cutAfter(n);
        if (write(kFile, 1, kNext) != Error::OK || read(kFile) != kNext || listed() != others + 1) r.retry++;
        if (remove(kFile) != Error::OK || read(kFile) != kNoFile || listed() != others) r.retry++;
    }
    cutAfter(r.writes);
    return r;
}

Sweep replace(uint32_t blocks) {
    return sweep(kOld, kNew, [blocks]() { return write(kFile, blocks, kNew); });
}

// What holds for every replacement.
void requireSound(const Sweep& r) {
    CAPTURE(r.writes, r.missing);
    CHECK(r.error == Error::OK);
    CHECK(r.startsOld);
    CHECK(r.endsNew);
    CHECK(r.broken == 0u);
    CHECK(r.backwards == 0u);
    CHECK(r.retry == 0u);
    CHECK(r.kernel == 0u);
}

// F<from>..F<to> still hold what fill() wrote.
bool fillersIntact(unsigned from, unsigned to) {
    for (unsigned n = from; n <= to; n++) {
        if (read(filler(n)) != static_cast<int>(n)) return false;
    }
    return true;
}

}  // namespace

void psyqo::MemoryCard::readSector(Port, uint16_t sector, void* buffer, eastl::function<void(Error)>&& callback) {
    __builtin_memcpy(buffer, s_card[sector], 128);
    s_pending = eastl::move(callback);
    s_pendingError = Error::OK;
}

void psyqo::MemoryCard::writeSector(Port, uint16_t sector, const void* buffer,
                                    eastl::function<void(Error)>&& callback) {
    s_pending = eastl::move(callback);
    s_pendingError = s_budget ? Error::OK : Error::NoCard;
    if (!s_budget) return;
    s_budget--;
    __builtin_memcpy(s_card[sector], buffer, 128);
    if (!s_logging) return;
    if (s_logLen < kMaxLog) {
        s_log[s_logLen].sector = sector;
        __builtin_memcpy(s_log[s_logLen].bytes, buffer, 128);
    }
    s_logLen++;
}

TEST_CASE("replacing a file with blocks to spare always leaves the old or the new one", "[memory-card]") {
    static const struct {
        uint32_t oldBlocks, newBlocks;
    } sizes[] = {{1, 1}, {2, 2}, {1, 3}, {3, 1}};
    for (auto& size : sizes) {
        CAPTURE(size.oldBlocks, size.newBlocks);
        format();
        write(kFile, size.oldBlocks, kOld);
        fill(1, 2);
        Sweep r = replace(size.newBlocks);
        requireSound(r);
        CHECK(r.missing == 0u);
        CHECK(fillersIntact(1, 2));
        CHECK(freeBlocks() == 13 - size.newBlocks);
    }
}

TEST_CASE("replacing a file takes deleted blocks before the file's own", "[memory-card]") {
    // The deleted block below the file, then above it.
    for (unsigned gone : {1u, 2u}) {
        CAPTURE(gone);
        format();
        if (gone == 1) fill(1, 1);
        write(kFile, 1, kOld);
        fill(gone == 1 ? 2 : 1, 14);
        remove(filler(gone));
        Sweep r = replace(1);
        requireSound(r);
        CHECK(r.missing == 0u);
        CHECK(fillersIntact(3, 14));
    }
    // One block never used and one deleted, with the file between them.
    format();
    fill(1, 1);
    write(kFile, 2, kOld);
    fill(2, 12);
    remove(filler(1));
    Sweep r = replace(2);
    requireSound(r);
    CHECK(r.missing == 0u);
    CHECK(fillersIntact(2, 12));
}

TEST_CASE("replacing a file that has to give up its own blocks never mixes the two", "[memory-card]") {
    // Files F01.. on the card, and the sizes. The first four cards are full,
    // the last two have one block to spare, which is not enough.
    static const struct {
        unsigned fillers;
        uint32_t oldBlocks, newBlocks;
    } cases[] = {{14, 1, 1}, {13, 2, 2}, {12, 3, 1}, {12, 3, 2}, {12, 2, 2}, {12, 2, 3}};
    for (auto& c : cases) {
        CAPTURE(c.fillers, c.oldBlocks, c.newBlocks);
        format();
        fill(1, 2);
        write(kFile, c.oldBlocks, kOld);
        fill(3, c.fillers);
        Sweep r = replace(c.newBlocks);
        requireSound(r);
        CHECK(r.missing != 0u);
        CHECK(fillersIntact(1, c.fillers));
        CHECK(freeBlocks() == 15 - c.fillers - c.newBlocks);
    }
}

TEST_CASE("a file that does not fit is refused before anything is written", "[memory-card]") {
    format();
    fill(1, 13);
    write(kFile, 1, kOld);
    s_logLen = 0;
    s_logging = true;
    Error e = write(kFile, 3, kNew);
    s_logging = false;
    CHECK(e == Error::OutOfSpace);
    CHECK(s_logLen == 0u);
    CHECK(read(kFile) == kOld);
}

TEST_CASE("a card pulled mid-write reports the error and keeps the old file", "[memory-card]") {
    format();
    write(kFile, 1, kOld);
    s_budget = 30;
    Error e = write(kFile, 1, kNew);
    s_budget = ~0u;
    CHECK(e == Error::NoCard);
    CHECK(read(kFile) == kOld);
}

TEST_CASE("two entries of one name are both cleaned up", "[memory-card]") {
    // The card as a cut between the new entry and the old one's deletion
    // leaves it, with the version that reads back first in block 1.
    auto twoEntries = [](unsigned fillers) {
        format();
        write(kFile, 1, kOld);
        fill(1, fillers);
        Sweep r = replace(1);
        cutAfter(r.firstWithTwo);
        return r.firstWithTwo != 0 && read(kFile) == kOld && listed() == fillers + 2;
    };
    for (unsigned fillers : {2u, 13u}) {
        CAPTURE(fillers);
        REQUIRE(twoEntries(fillers));
        // The other entry's version, kNew, must never come up.
        const uint32_t files = listed();
        __builtin_memcpy(s_before, s_card, sizeof(s_card));
        s_logLen = 0;
        s_logging = true;
        Error e = write(kFile, 1, kNext);
        s_logging = false;
        CHECK(e == Error::OK);
        unsigned bad = 0;
        for (uint32_t n = 0; n <= s_logLen; n++) {
            cutAfter(n);
            int now = read(kFile);
            if (now != kOld && now != kNext) bad++;
        }
        CHECK(bad == 0u);
        CHECK(read(kFile) == kNext);
        CHECK(listed() == files - 1);
        CHECK(fillersIntact(1, fillers));
    }

    REQUIRE(twoEntries(2));
    __builtin_memcpy(s_before, s_card, sizeof(s_card));
    s_logLen = 0;
    s_logging = true;
    CHECK(remove(kFile) == Error::OK);
    s_logging = false;
    unsigned bad = 0;
    for (uint32_t n = 0; n <= s_logLen; n++) {
        cutAfter(n);
        int now = read(kFile);
        if (now != kOld && now != kNoFile) bad++;
    }
    CHECK(bad == 0u);
    CHECK(read(kFile) == kNoFile);
    CHECK(listed() == 2u);
    CHECK(freeBlocks() == 13u);
}

TEST_CASE("a file's blocks are chained in ascending order", "[memory-card]") {
    // The replacement needs the free block 15 and the old copy's block 1. The
    // kernel and the retail BIOS only ever chain a file's blocks low to high.
    // A chain from 15 to 1 would leave, once deleted, a link from 15 into
    // whatever file block 1 is given to next.
    format();
    write(kFile, 1, kOld);
    fill(1, 13);  // F01..F13 fill blocks 2..14, leaving only block 15 free
    write(kFile, 2, kNew);
    CHECK(read(kFile) == kNew);
    Chain c = chainOf(kFile);
    CAPTURE(c.length, c.low, c.high);
    CHECK(c.length == 2u);
    CHECK(c.low == 1u);    // the reclaimed block
    CHECK(c.high == 15u);  // the free block
    CHECK(c.ascends);
}

TEST_CASE("no deleted file's entry leads to a block in use", "[memory-card]") {
    // FILE's head lands in block 1 and its tail in block 15, then it shrinks.
    format();
    write(kFile, 1, kOld);
    fill(1, 13);
    write(kFile, 2, kOld);
    REQUIRE(s_card[1][0] == 0x51);
    REQUIRE(nextOf(1) == 14u);
    Sweep r = replace(1);
    CHECK(r.error == Error::OK);
    CHECK(r.kernel == 0u);

    // The same chain deleted, then its blocks given to another file.
    format();
    write(kFile, 1, kOld);
    fill(1, 13);
    write(kFile, 2, kOld);
    remove(kFile);
    CHECK(write("OTHER", 1, kNew) == Error::OK);
    CHECK_FALSE(kernelWouldFreeAFile());
}
