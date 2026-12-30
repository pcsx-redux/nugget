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

// The memory card manager itself, on two cards made up in memory: see stand-in/,
// whose headers take the place of psyqo's here. Its source is included, so that
// the object of the real thing next to it is left alone.
#include "psyqo/kernel.hh"
#include "shello/cards.cpp"
#include "snitch_all.hpp"

port::Slot port::g_slots[2];
std::coroutine_handle<> port::g_waiting;

namespace {

using shello::CardDirectory;
using shello::Cards;
using State = Cards::State;
using port::g_slots;

psyqo::GPU s_gpu;
shello::Tiles s_tiles;
Cards s_cards;

// Up to the next transfer or wait. A coroutine that ends hands over to the one
// that waits for it by way of psyqo's queue.
void step() {
    if (auto handle = port::g_waiting) {
        port::g_waiting = nullptr;
        handle.resume();
    }
    for (int i = 0; (i < 10) && !port::g_waiting; i++) psyqo::Kernel::Internal::pumpCallbacks();
}

void seal(uint8_t *sector) {
    uint8_t sum = 0;
    for (int i = 0; i < 127; i++) sum ^= sector[i];
    sector[127] = sum;
}

void entry(int slot, int block, int state, unsigned size, unsigned next, const char *name) {
    uint8_t *sector = g_slots[slot].sectors[block];
    for (int i = 0; i < 128; i++) sector[i] = 0;
    sector[0] = state;
    for (int i = 0; i < 4; i++) sector[4 + i] = size >> (i * 8);
    sector[8] = next;
    sector[9] = next >> 8;
    for (int i = 0; name[i]; i++) sector[10 + i] = name[i];
    seal(sector);
}

void format(int slot) {
    auto &card = g_slots[slot];
    card = {};
    card.present = true;
    card.badSector = -1;
    card.sectors[0][0] = 'M';
    card.sectors[0][1] = 'C';
    seal(card.sectors[0]);
    for (int block = 1; block < 16; block++) entry(slot, block, 0xa0, 0, 0xffff, "");
    // The list of replaced sectors, with nothing on it.
    for (int sector = 16; sector < 36; sector++) {
        for (int i = 0; i < 10; i++) card.sectors[sector][i] = (i < 4) || (i > 7) ? 0xff : 0;
        seal(card.sectors[sector]);
    }
}

// What the player sees of slot 0 while this many transfers and waits go by.
struct Seen {
    bool reading = false;
    bool broken = false;
    bool ready = false;
};
Seen watch(int steps) {
    Seen seen;
    for (int i = 0; i < steps; i++) {
        step();
        const auto state = s_cards.card(0).state;
        seen.reading |= state == State::Reading;
        seen.broken |= state == State::Broken;
        seen.ready |= state == State::Ready;
    }
    return seen;
}

void start() {
    port::g_waiting = nullptr;
    s_cards.prepare(s_gpu, s_tiles);
    s_cards.start();
}

void stop() {
    s_cards.stop();
    for (int i = 0; (i < 1000) && !s_cards.done(); i++) step();
    CHECK(s_cards.done());
}

}  // namespace

TEST_CASE("a card that is still being pushed in", "[ports]") {
    format(0);
    format(1);
    entry(0, 1, 0x51, 8192, 0xffff, "BASLUS-00000SAVE");
    g_slots[0].badSector = 3;
    g_slots[0].failures = 1;
    start();
    // Up to the failure.
    for (int i = 0; (i < 400) && (s_cards.card(0).state != State::Broken); i++) step();
    CHECK(s_cards.card(0).state == State::Broken);
    const auto seen = watch(400);
    CHECK(s_cards.card(0).state == State::Ready);
    CHECK(s_cards.card(0).directory.saveCount() == 1);
    // There is nothing to say before the card is read.
    CHECK_FALSE(seen.reading);
    stop();
}

TEST_CASE("a card that is really broken", "[ports]") {
    format(0);
    format(1);
    g_slots[0].badSector = 3;
    g_slots[0].failures = 0x7fffffff;
    start();
    watch(400);
    CHECK(s_cards.card(0).state == State::Broken);
    g_slots[0].loads = 0;
    g_slots[1].reads = 0;
    const auto seen = watch(8000);
    CHECK_FALSE(seen.reading);
    CHECK_FALSE(seen.ready);
    // The other card gets looked at nearly every time that one does. At four steps
    // a round this is up to 2000 looks, and trying again is the exception.
    CHECK(g_slots[1].reads > 1700);
    CHECK(g_slots[0].loads > 5);
    CHECK(g_slots[0].loads < 30);

    // Never too late, though.
    g_slots[0].badSector = -1;
    watch(1000);
    CHECK(s_cards.card(0).state == State::Ready);

    // Another card starts from scratch.
    g_slots[0].present = false;
    watch(10);
    CHECK(s_cards.card(0).state == State::Empty);
    g_slots[0].present = true;
    g_slots[0].badSector = 3;
    g_slots[0].failures = 1;
    watch(200);
    CHECK(s_cards.card(0).state == State::Ready);
    stop();
}

TEST_CASE("copies next to a damaged save of the same name", "[ports]") {
    format(0);
    format(1);
    entry(0, 1, 0x51, 8192, 0xffff, "BASLUS-00000SAVE");
    // Says two blocks, and has one.
    entry(1, 1, 0x51, 16384, 0xffff, "BASLUS-00000SAVE");
    start();
    watch(400);
    REQUIRE(s_cards.card(0).directory.saveCount() == 1);
    REQUIRE(s_cards.card(1).directory.saveCount() == 0);
    for (auto operation : {Cards::Operation::Copy, Cards::Operation::Move}) {
        s_cards.request(operation, 0, 0);
        for (int i = 0; (i < 2000) && s_cards.busy(); i++) step();
        CHECK_FALSE(s_cards.busy());
        CHECK(s_cards.result() == Cards::Result::Damaged);
        // Both cards are as they were.
        CHECK(g_slots[0].sectors[1][0] == 0x51);
        CHECK(g_slots[1].sectors[1][0] == 0x51);
        CHECK(g_slots[1].sectors[2][0] == 0xa0);
    }
    stop();
}

TEST_CASE("brings back a save next to a damaged one of the same name", "[ports]") {
    format(0);
    format(1);
    g_slots[1].present = false;
    entry(0, 1, 0xa1, 8192, 0xffff, "BASLUS-00000SAVE");
    entry(0, 2, 0x51, 16384, 0xffff, "BASLUS-00000SAVE");
    start();
    watch(400);
    REQUIRE(s_cards.card(0).directory.saveCount() == 1);
    s_cards.request(Cards::Operation::Restore, 0, 0);
    for (int i = 0; (i < 2000) && s_cards.busy(); i++) step();
    CHECK(s_cards.result() == Cards::Result::Damaged);
    CHECK(g_slots[0].sectors[1][0] == 0xa1);
    stop();
}
