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

#include <stdint.h>

#include "shello/carddirectory.hh"
#include "snitch_all.hpp"

// The memory card manager's directory changes, against a card that can lose power
// after any single write. The card here is its 15 directory entries plus one tag
// per block standing for the 8 KB of data in it, so "the right data" is exact.
//
// After every write, a freshly parsed directory has to show every save that had
// nothing to do with the operation, with its own data; and nothing at all, not
// even something it offers to bring back, with data that isn't its own.

using shello::CardDirectory;

namespace {

constexpr int SLOTS = CardDirectory::SLOTS;

// A save's data: the letter in its name, and which of its blocks this is.
using Tag = uint16_t;
Tag tagFor(char letter, int index) { return (uint8_t(letter) << 8) | index; }

struct Card {
    CardDirectory::Frame frames[SLOTS];
    Tag data[SLOTS + 1];

    Card() {
        for (auto &frame : frames) CardDirectory::freeFrame(&frame);
        for (auto &tag : data) tag = 0;
    }
    void load(CardDirectory *directory) const {
        for (int i = 0; i < SLOTS; i++) directory->frames[i] = frames[i];
        directory->parse();
    }
};

struct Random {
    uint32_t state = 0x2f6e2b1;
    unsigned operator()(unsigned range) {
        state = state * 1664525 + 1013904223;
        return (state >> 16) % range;
    }
};

// What went wrong, or nullptr.
const char *inspect(const Card &card, uint32_t expected) {
    static CardDirectory directory;
    card.load(&directory);
    uint32_t seen = 0;
    for (int i = 0; i < directory.saveCount(); i++) {
        const auto &save = directory.save(i);
        const char letter = save.name[0];
        for (int b = 0; b < save.count; b++) {
            if (card.data[save.blocks[b]] != tagFor(letter, b)) {
                return save.deleted ? "offers to restore a save over someone else's data" : "a save has the wrong data";
            }
        }
        if (save.deleted) continue;
        if (seen & (1u << (letter - 'A'))) return "the same save twice";
        seen |= 1u << (letter - 'A');
    }
    return ((seen & expected) == expected) ? nullptr : "a save is gone";
}

// Runs an operation on the card, checking after each write.
struct Operation {
    Card *card;
    CardDirectory *directory;
    uint32_t bystanders;
    const char *problem = nullptr;
    int cutAfter = -1;
    int writes = 0;

    bool cut() const { return (cutAfter >= 0) && (writes >= cutAfter); }
    void wrote() {
        writes++;
        if (!problem) problem = inspect(*card, bystanders);
    }
    void entries(const CardDirectory::Writes &plan, int from, int to) {
        for (int i = from; (i < to) && !cut(); i++) {
            const int slot = plan.slots[i];
            if (i < plan.beforeData) {
                CardDirectory::freeFrame(&card->frames[slot]);
            } else {
                card->frames[slot] = directory->frames[slot];
            }
            wrote();
        }
    }
};

CardDirectory::Frame firstEntry(char letter, int count) {
    CardDirectory::Frame frame;
    for (auto &b : frame.bytes) b = 0;
    frame.bytes[0] = 0x51;
    const uint32_t size = count * 8192;
    for (int i = 0; i < 4; i++) frame.bytes[4 + i] = size >> (i * 8);
    frame.bytes[10] = letter;
    return frame;
}

uint32_t liveSaves(const CardDirectory &directory) {
    uint32_t mask = 0;
    for (int i = 0; i < directory.saveCount(); i++) {
        if (!directory.save(i).deleted) mask |= 1u << (directory.save(i).name[0] - 'A');
    }
    return mask;
}

const char *insert(Card *card, char letter, int count, int cutAfter, bool *done, int *writes) {
    static CardDirectory directory;
    card->load(&directory);
    const auto frame = firstEntry(letter, count);
    CardDirectory::Save save = {};
    save.count = count;
    save.name = reinterpret_cast<const char *>(frame.bytes + 10);
    uint8_t blocks[SLOTS];
    CardDirectory::Writes plan;
    Operation op = {.card = card, .directory = &directory, .bystanders = liveSaves(directory), .cutAfter = cutAfter};
    *done = directory.insert(save, frame, blocks, &plan);
    if (!*done) return nullptr;
    op.entries(plan, 0, plan.beforeData);
    for (int b = 0; (b < count) && !op.cut(); b++) {
        card->data[blocks[b]] = tagFor(letter, b);
        op.wrote();
    }
    op.entries(plan, plan.beforeData, plan.count);
    *writes = op.writes;
    return op.problem;
}

const char *change(Card *card, char letter, bool restore, int cutAfter, bool *done, int *writes) {
    static CardDirectory directory;
    card->load(&directory);
    *done = false;
    for (int i = 0; i < directory.saveCount(); i++) {
        const auto save = directory.save(i);
        if ((save.name[0] != letter) || (save.deleted != restore)) continue;
        uint32_t bystanders = liveSaves(directory);
        if (!restore) bystanders &= ~(1u << (letter - 'A'));
        Operation op = {.card = card, .directory = &directory, .bystanders = bystanders, .cutAfter = cutAfter};
        CardDirectory::Writes plan;
        if (restore) {
            *done = directory.restore(save, &plan);
        } else {
            directory.remove(save, &plan);
            *done = true;
        }
        if (*done) op.entries(plan, 0, plan.count);
        *writes = op.writes;
        return op.problem;
    }
    return nullptr;
}

int freeBlocks(const Card &card) {
    static CardDirectory directory;
    card.load(&directory);
    return directory.freeBlocks();
}

}  // namespace

TEST_CASE("a save comes, goes, and comes back", "[cards]") {
    Card card;
    bool done;
    int writes = 0;
    CHECK(freeBlocks(card) == 15);
    CHECK(insert(&card, 'A', 3, -1, &done, &writes) == nullptr);
    CHECK(done);
    CHECK(writes == 6);
    CHECK(card.frames[0].bytes[0] == 0x51);
    CHECK(card.frames[1].bytes[0] == 0x52);
    CHECK(card.frames[2].bytes[0] == 0x53);
    CHECK(card.frames[0].bytes[8] == 1);
    CHECK(card.frames[2].bytes[8] == 0xff);
    CHECK(card.frames[1].bytes[10] == 0);
    CHECK(freeBlocks(card) == 12);
    CHECK(insert(&card, 'A', 1, -1, &done, &writes) == nullptr);
    CHECK_FALSE(done);

    CHECK(change(&card, 'A', false, -1, &done, &writes) == nullptr);
    CHECK(done);
    CHECK(card.frames[0].bytes[0] == 0xa1);
    CHECK(card.frames[1].bytes[0] == 0xa2);
    CHECK(card.frames[2].bytes[0] == 0xa3);
    CHECK(freeBlocks(card) == 15);

    CHECK(change(&card, 'A', true, -1, &done, &writes) == nullptr);
    CHECK(done);
    CHECK(freeBlocks(card) == 12);
    CHECK(inspect(card, 1) == nullptr);
}

TEST_CASE("a full card, and deleted saves as the last resort", "[cards]") {
    Card card;
    bool done;
    int writes;
    CHECK(insert(&card, 'A', 5, -1, &done, &writes) == nullptr);
    CHECK(insert(&card, 'B', 5, -1, &done, &writes) == nullptr);
    CHECK(change(&card, 'A', false, -1, &done, &writes) == nullptr);
    // There are 5 blocks that hold nothing, so A can still come back after this.
    CHECK(insert(&card, 'C', 5, -1, &done, &writes) == nullptr);
    CHECK(done);
    static CardDirectory directory;
    card.load(&directory);
    CHECK(directory.saveCount() == 3);
    // And now it cannot.
    CHECK(insert(&card, 'D', 1, -1, &done, &writes) == nullptr);
    CHECK(done);
    card.load(&directory);
    CHECK(directory.saveCount() == 3);
    CHECK(insert(&card, 'E', 5, -1, &done, &writes) == nullptr);
    CHECK_FALSE(done);
}

TEST_CASE("entries that make no sense", "[cards]") {
    Card card;
    bool done;
    int writes;
    static CardDirectory directory;
    insert(&card, 'A', 3, -1, &done, &writes);
    insert(&card, 'B', 1, -1, &done, &writes);

    SECTION("a loop") {
        card.frames[2].bytes[8] = 1;
        card.frames[2].bytes[9] = 0;
        card.frames[2].bytes[127] ^= 0xff ^ 1 ^ 0xff;
        card.load(&directory);
        CHECK(directory.saveCount() == 1);
        CHECK(directory.freeBlocks() == 11);
    }
    SECTION("a link off the card") {
        card.frames[2].bytes[8] = 200;
        card.frames[2].bytes[127] ^= 0xff ^ 200;
        card.load(&directory);
        CHECK(directory.saveCount() == 1);
        CHECK(directory.freeBlocks() == 11);
    }
    SECTION("a bad checksum") {
        card.frames[9].bytes[20] ^= 1;
        card.load(&directory);
        CHECK(directory.saveCount() == 2);
        CHECK(directory.freeBlocks() == 10);
    }
    SECTION("a save with a bad first entry keeps its other blocks") {
        card.frames[0].bytes[20] ^= 1;
        card.load(&directory);
        CHECK(directory.saveCount() == 1);
        CHECK(directory.freeBlocks() == 11);
    }
    SECTION("two saves that share a block") {
        card.frames[3].bytes[4 + 1] = 0x40;
        card.frames[3].bytes[8] = 2;
        card.frames[3].bytes[9] = 0;
        card.frames[3].bytes[127] ^= 0x20 ^ 0x40 ^ 0xff ^ 2 ^ 0xff;
        card.load(&directory);
        CHECK(directory.saveCount() == 0);
        CHECK(directory.freeBlocks() == 11);
    }
    SECTION("a link into a free block") {
        card.frames[2].bytes[8] = 8;
        card.frames[2].bytes[9] = 0;
        card.frames[2].bytes[127] ^= 0xff ^ 8 ^ 0xff;
        card.load(&directory);
        CHECK(directory.saveCount() == 1);
        CHECK(directory.freeBlocks() == 10);
    }
}

TEST_CASE("a damaged save keeps its name", "[cards]") {
    Card card;
    bool done;
    int writes;
    static CardDirectory directory;
    insert(&card, 'A', 2, -1, &done, &writes);
    insert(&card, 'B', 1, -1, &done, &writes);
    change(&card, 'A', false, -1, &done, &writes);
    // B is in block 3, and now its size says two blocks.
    card.frames[2].bytes[5] = 0x40;
    card.frames[2].bytes[127] ^= 0x20 ^ 0x40;
    CHECK(insert(&card, 'B', 1, -1, &done, &writes) == nullptr);
    CHECK_FALSE(done);
    // The same for A, which is on the card a second time, deleted.
    card.frames[2].bytes[10] = 'A';
    card.frames[2].bytes[127] ^= 'A' ^ 'B';
    card.load(&directory);
    CHECK(directory.saveCount() == 1);
    CHECK(change(&card, 'A', true, -1, &done, &writes) == nullptr);
    CHECK_FALSE(done);
    CHECK(card.frames[0].bytes[0] == 0xa1);
}

TEST_CASE("two deleted saves that lead to the same block", "[cards]") {
    Card card;
    bool done;
    int writes;
    static CardDirectory directory;
    insert(&card, 'A', 2, -1, &done, &writes);
    insert(&card, 'B', 2, -1, &done, &writes);
    change(&card, 'A', false, -1, &done, &writes);
    change(&card, 'B', false, -1, &done, &writes);
    card.load(&directory);
    CHECK(directory.saveCount() == 2);
    // B's data starts in block 3, and now goes on in A's second block.
    CHECK(card.frames[2].bytes[8] == 3);
    card.frames[2].bytes[8] = 1;
    card.frames[2].bytes[127] ^= 3 ^ 1;
    card.load(&directory);
    CHECK(directory.saveCount() == 0);
    CHECK(directory.freeBlocks() == 15);
}

TEST_CASE("a card of 8 blocks", "[cards]") {
    static CardDirectory directory;
    for (auto &frame : directory.frames) CardDirectory::freeFrame(&frame);
    directory.capacity = 8;
    directory.parse();
    CHECK(directory.freeBlocks() == 7);
    const auto frame = firstEntry('A', 7);
    CardDirectory::Save save = {.blocks = {}, .count = 7, .deleted = false, .name = "A"};
    uint8_t blocks[SLOTS];
    CardDirectory::Writes plan;
    CHECK(directory.insert(save, frame, blocks, &plan));
    for (int i = 0; i < 7; i++) CHECK(blocks[i] == i + 1);
    directory.parse();
    CHECK(directory.freeBlocks() == 0);
    directory.capacity = 16;
}

TEST_CASE("power cuts", "[cards]") {
    Random random;
    Card card;
    int cuts = 0;
    int operations = 0;
    const char *problem = nullptr;
    for (int i = 0; (i < 1500) && !problem; i++) {
        const char letter = 'A' + random(12);
        const unsigned what = random(5);
        const int cutAfter = random(4) == 0 ? int(random(12)) : -1;
        bool done = false;
        int writes = 0;
        if (what < 2) {
            // Never reuse the letter of a save that is on the card in any form: its
            // tags would look like the new one's.
            static CardDirectory directory;
            card.load(&directory);
            bool taken = false;
            for (int slot = 0; slot < SLOTS; slot++) taken |= char(card.frames[slot].bytes[10]) == letter;
            if (taken) continue;
            problem = insert(&card, letter, 1 + random(random(3) == 0 ? 15 : 4), cutAfter, &done, &writes);
        } else {
            problem = change(&card, letter, what == 4, cutAfter, &done, &writes);
        }
        if (done) operations++;
        if (done && (cutAfter >= 0)) cuts++;
        if (!problem) problem = inspect(card, 0);
        CAPTURE(i);
        CAPTURE(problem ? problem : "");
        REQUIRE(problem == nullptr);
    }
    // The run has to have done something.
    CHECK(operations > 300);
    CHECK(cuts > 50);
}
