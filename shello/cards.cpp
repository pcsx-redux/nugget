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

#include "shello/cards.hh"

#include "psyqo/gpu.hh"
#include "psyqo/sio0-bus.hh"

namespace shello {

using namespace psyqo::timer_literals;

static constexpr int SECTORS_PER_BLOCK = 64;
static constexpr int OFFSET_ICON_FLAG = 2;
static constexpr int OFFSET_TITLE = 4;
static constexpr int OFFSET_PALETTE = 0x60;

// How many looks at a card that could not be read go by before the next try: one,
// then twice as many each time, up to this. That is about a quarter of a minute.
static constexpr int MAX_PAUSE = 128;

static bool same(const CardDirectory::Frame &a, const CardDirectory::Frame &b) {
    return __builtin_memcmp(a.bytes, b.bytes, sizeof(a.bytes)) == 0;
}

void Cards::prepare(psyqo::GPU &gpu, Tiles &tiles) {
    m_gpu = &gpu;
    m_tiles = &tiles;
    m_device.prepare();
}

void Cards::start() {
    m_stop = false;
    m_operation = Operation::None;
    for (auto &card : m_cards) card.state = State::Reading;
    m_coroutine = run();
    m_coroutine.resume();
}

void Cards::request(Operation operation, int slot, int save) {
    m_slot = slot;
    m_save = save;
    m_generation = m_cards[slot].generation;
    m_progress = 0;
    m_result = Result::None;
    m_operation = operation;
}

psyqo::Coroutine<> Cards::run() {
    // The pads get polled in between two sectors.
    psyqo::SIO0Bus::acquire();
    psyqo::SIO0Bus::allowPollsBetweenTransfers(true);
    int slot = 0;
    while (!m_stop) {
        if (m_operation != Operation::None) {
            m_result = co_await perform();
            m_operation = Operation::None;
        }
        co_await watch(slot);
        slot ^= 1;
        co_await m_gpu->delay(50_ms);
    }
    psyqo::SIO0Bus::allowPollsBetweenTransfers(false);
    psyqo::SIO0Bus::release();
}

// Looks at one more entry of the directory each time, to notice another card.
psyqo::Coroutine<> Cards::watch(int slot) {
    auto &card = m_cards[slot];
    auto &retry = m_retries[slot];
    bool again = false;
    if (card.state != State::Reading) {
        auto &watched = m_watched[slot];
        const bool ready = card.state == State::Ready;
        const int sector = ready ? watched + 1 : 0;
        const auto error = co_await read(slot, sector, &m_buffer);
        if (ready) {
            if (++watched >= card.directory.capacity - 1) watched = 0;
            if ((error == Error::OK) && same(m_buffer, card.directory.frames[sector - 1])) co_return;
        } else if (error == Error::NoCard) {
            card.state = State::Empty;
            co_return;
        } else if (card.state != State::Empty) {
            // Still the same card that makes no sense, as far as anyone can tell.
            if ((card.state != State::Broken) || (error != Error::OK)) co_return;
            // It does answer, so it may have been halfway in the slot before. A card
            // that is really broken would keep the port busy with this, hence the pause.
            if (retry.looks > 0) {
                retry.looks--;
                co_return;
            }
            retry.looks = retry.pause;
            if (retry.pause < MAX_PAUSE) retry.pause *= 2;
            again = true;
        }
    }
    // Nothing changes on screen for another try, unless it works.
    if (!again) {
        card.state = State::Reading;
        retry = {};
    }
    card.state = co_await load(slot);
    if (card.state == State::Ready) co_await loadInfo(slot);
}

psyqo::Coroutine<Cards::State> Cards::load(int slot) {
    auto &directory = m_cards[slot].directory;
    m_cards[slot].generation++;
    auto error = co_await read(slot, 0, &m_buffer);
    if (error != Error::OK) co_return error == Error::NoCard ? State::Empty : State::Broken;
    if ((m_buffer.bytes[0] != 'M') || (m_buffer.bytes[1] != 'C')) co_return State::Unformatted;

    for (int i = 0; i < CardDirectory::SLOTS; i++) {
        error = co_await read(slot, i + 1, &directory.frames[i]);
        if (error != Error::OK) co_return error == Error::NoCard ? State::Empty : State::Broken;
    }

    // Smaller cards show the same sectors over and over. Look for the whole
    // directory, as some formatting programs leave copies of the first sector.
    directory.capacity = CardDirectory::SLOTS + 1;
    for (int blocks = 2; blocks <= CardDirectory::SLOTS; blocks *= 2) {
        bool repeats = true;
        for (int i = 0; repeats && (i <= CardDirectory::SLOTS); i++) {
            error = co_await read(slot, blocks * SECTORS_PER_BLOCK + i, &m_readBack);
            // Past the end, unless it was a glitch.
            if (error == Error::BadSector) {
                error = co_await read(slot, blocks * SECTORS_PER_BLOCK + i, &m_readBack);
                if (error == Error::BadSector) break;
            }
            if (error != Error::OK) co_return error == Error::NoCard ? State::Empty : State::Broken;
            repeats = same(m_readBack, i == 0 ? m_buffer : directory.frames[i - 1]);
        }
        if (repeats) {
            directory.capacity = blocks;
            break;
        }
    }
    for (int i = directory.capacity - 1; i < CardDirectory::SLOTS; i++) {
        CardDirectory::freeFrame(&directory.frames[i]);
    }
    directory.parse();
    for (auto &info : m_cards[slot].info) {
        info.icons = 0;
        info.title[0] = 0;
    }
    m_watched[slot] = 0;
    co_return State::Ready;
}

// Titles and the first picture of each icon, then the pictures that make it move.
psyqo::Coroutine<> Cards::loadInfo(int slot) {
    auto &card = m_cards[slot];
    uint8_t frames[SAVES];
    for (int frame = 0; frame < ICON_FRAMES; frame++) {
        for (int i = 0; i < card.directory.saveCount(); i++) {
            auto &info = card.info[i];
            const int sector = card.directory.save(i).blocks[0] * SECTORS_PER_BLOCK;
            if (frame == 0) {
                frames[i] = 0;
                const auto error = co_await read(slot, sector, &m_buffer);
                if (error == Error::NoCard) co_return;
                if (error != Error::OK) continue;
                if ((m_buffer.bytes[0] != 'S') || (m_buffer.bytes[1] != 'C')) continue;
                __builtin_memcpy(info.title, m_buffer.bytes + OFFSET_TITLE, 64);
                info.title[64] = 0;
                const uint8_t flag = m_buffer.bytes[OFFSET_ICON_FLAG];
                frames[i] = ((flag & 0xf0) == 0x10) && ((flag & 3) != 0) ? flag & 3 : 1;
                auto &palette = m_tiles->changePalette(iconPalette(slot, i));
                __builtin_memcpy(palette.colors, m_buffer.bytes + OFFSET_PALETTE, sizeof(palette.colors));
            }
            if (frame >= frames[i]) continue;
            const auto error = co_await read(slot, sector + 1 + frame, &m_buffer);
            if (error == Error::NoCard) co_return;
            if (error != Error::OK) {
                frames[i] = 0;
                continue;
            }
            auto &pixels = m_tiles->change(iconTile(slot, i, frame));
            __builtin_memcpy(pixels.words, m_buffer.bytes, sizeof(pixels.words));
            info.icons = frame + 1;
        }
    }
}

// Done if the directory on the card is still the one in memory, leaving out the
// entries that are being changed.
psyqo::Coroutine<Cards::Result> Cards::checkUnchanged(int slot, const CardDirectory::Writes *except) {
    auto &card = m_cards[slot];
    uint16_t skipped = 0;
    if (except) {
        for (int i = 0; i < except->count; i++) skipped |= 1 << except->slots[i];
    }
    if (card.state != State::Ready) co_return Result::NoOtherCard;
    for (int i = 0; i < card.directory.capacity - 1; i++) {
        if (skipped & (1 << i)) continue;
        const auto error = co_await read(slot, i + 1, &m_buffer);
        if (error == Error::NoCard) co_return Result::Removed;
        if (error != Error::OK) co_return Result::CannotRead;
        if (!same(m_buffer, card.directory.frames[i])) co_return Result::Changed;
    }
    co_return Result::Done;
}

// The BIOS can keep a list of worn out sectors, whose data is somewhere else.
// Nothing here follows it, so blocks with such a sector are left alone.
psyqo::Coroutine<Cards::Result> Cards::checkReplacements(int slot, const uint8_t *blocks, int count) {
    for (int i = 0; i < 20; i++) {
        const auto error = co_await read(slot, 16 + i, &m_buffer);
        if (error == Error::NoCard) co_return Result::Removed;
        if (error != Error::OK) co_return Result::CannotRead;
        if (!CardDirectory::isValid(m_buffer)) continue;
        const uint8_t *p = m_buffer.bytes;
        const uint32_t sector = p[0] | (p[1] << 8) | (p[2] << 16) | (p[3] << 24);
        for (int b = 0; b < count; b++) {
            if (sector / SECTORS_PER_BLOCK == blocks[b]) co_return Result::CannotRead;
        }
    }
    co_return Result::Done;
}

psyqo::Coroutine<Cards::Result> Cards::write(int slot, int sector, const Frame *frame) {
    for (int attempt = 0; attempt < 3; attempt++) {
        auto error = co_await m_device.writeSector(port(slot), sector, frame->bytes);
        if (error == Error::NoCard) co_return Result::Removed;
        if (error != Error::OK) continue;
        error = co_await read(slot, sector, &m_readBack);
        if (error == Error::NoCard) co_return Result::Removed;
        if ((error == Error::OK) && same(*frame, m_readBack)) co_return Result::Done;
    }
    co_return Result::CannotWrite;
}

psyqo::Coroutine<Cards::Result> Cards::writeEntries(int slot, const CardDirectory::Writes *writes, int from, int to) {
    static Frame freed;
    CardDirectory::freeFrame(&freed);
    for (int i = from; i < to; i++) {
        const int entry = writes->slots[i];
        const Frame *frame = i < writes->beforeData ? &freed : &m_cards[slot].directory.frames[entry];
        auto result = co_await write(slot, entry + 1, frame);
        if (result != Result::Done) co_return result;
    }
    co_return Result::Done;
}

psyqo::Coroutine<Cards::Result> Cards::copy(int from, const CardDirectory::Save *save, int to) {
    auto &source = m_cards[from].directory;
    auto &target = m_cards[to].directory;
    if (target.isTaken(save->name)) co_return target.find(save->name) ? Result::Exists : Result::Damaged;
    CardDirectory::Writes writes;
    uint8_t blocks[SAVES];
    if (!target.insert(*save, source.frames[save->blocks[0] - 1], blocks, &writes)) co_return Result::NoRoom;

    auto result = co_await checkReplacements(from, save->blocks, save->count);
    if (result != Result::Done) co_return result;
    result = co_await checkReplacements(to, blocks, save->count);
    if (result != Result::Done) co_return result == Result::CannotRead ? Result::CannotWrite : result;

    result = co_await writeEntries(to, &writes, 0, writes.beforeData);
    if (result != Result::Done) co_return result;
    const int sectors = save->count * SECTORS_PER_BLOCK;
    for (int i = 0; i < sectors; i++) {
        const int block = i / SECTORS_PER_BLOCK;
        const int sector = i % SECTORS_PER_BLOCK;
        const auto error = co_await read(from, save->blocks[block] * SECTORS_PER_BLOCK + sector, &m_buffer);
        if (error == Error::NoCard) co_return Result::Removed;
        if (error != Error::OK) co_return Result::CannotRead;
        result = co_await write(to, blocks[block] * SECTORS_PER_BLOCK + sector, &m_buffer);
        if (result != Result::Done) co_return result;
        m_progress = i * 256 / sectors;
    }

    // Somebody could have swapped a card between two sectors.
    result = co_await checkUnchanged(from, nullptr);
    if (result == Result::Done) result = co_await checkUnchanged(to, &writes);
    if (result != Result::Done) co_return result;

    result = co_await writeEntries(to, &writes, writes.beforeData, writes.count);
    if (result == Result::CannotWrite) {
        // Nothing refers to the entries that did get written. Free them, so that
        // their blocks are not lost to a console that counts them as used.
        for (int i = writes.count - 1; i >= writes.beforeData; i--) {
            CardDirectory::freeFrame(&target.frames[writes.slots[i]]);
            co_await write(to, writes.slots[i] + 1, &target.frames[writes.slots[i]]);
        }
    }
    co_return result;
}

psyqo::Coroutine<Cards::Result> Cards::perform() {
    const int slot = m_slot;
    const int other = slot ^ 1;
    const bool copies = (m_operation == Operation::Copy) || (m_operation == Operation::Move);
    auto &card = m_cards[slot];
    // Another card may have been read since the request.
    if ((card.generation != m_generation) || (m_save >= card.directory.saveCount())) co_return Result::Changed;
    auto result = co_await checkUnchanged(slot, nullptr);
    if (result != Result::Done) {
        if (result != Result::NoOtherCard) card.state = State::Reading;
        co_return result == Result::NoOtherCard ? Result::Changed : result;
    }
    // The entries change below.
    const auto save = card.directory.save(m_save);
    if (copies) {
        result = co_await checkUnchanged(other, nullptr);
        if (result == Result::NoOtherCard) co_return result;
        if (result == Result::Done) result = co_await copy(slot, &save, other);
        if ((result == Result::Exists) || (result == Result::Damaged) || (result == Result::NoRoom)) co_return result;
        m_cards[other].state = State::Reading;
        if (result != Result::Done) co_return result;
        if (m_operation == Operation::Copy) co_return result;
        if (co_await checkUnchanged(slot, nullptr) != Result::Done) {
            card.state = State::Reading;
            co_return Result::NotRemoved;
        }
    }
    CardDirectory::Writes writes;
    if (m_operation == Operation::Restore) {
        if (!card.directory.restore(save, &writes)) {
            co_return card.directory.find(save.name) ? Result::Exists : Result::Damaged;
        }
    } else {
        card.directory.remove(save, &writes);
    }
    result = co_await writeEntries(slot, &writes, 0, writes.count);
    card.state = State::Reading;
    if ((result != Result::Done) && (m_operation == Operation::Move)) co_return Result::NotRemoved;
    co_return result;
}

}  // namespace shello
