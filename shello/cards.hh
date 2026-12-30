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

#pragma once

#include <stdint.h>

#include "psyqo/coroutine.hh"
#include "psyqo/memory-card.hh"
#include "shello/carddirectory.hh"
#include "shello/tiles.hh"

namespace psyqo {
class GPU;
}

namespace shello {

// Keeps an eye on both memory card slots, reads what is on the cards, and copies,
// moves, deletes and restores saves.
//
// A save is copied as it is, sector by sector. Everything written is read back,
// and right before changing a card its directory is read again: if it is not the
// one on screen, nothing happens.
class Cards {
  public:
    static constexpr int SLOTS = 2;
    static constexpr int SAVES = CardDirectory::SLOTS;
    static constexpr int ICON_FRAMES = 3;

    enum class State : uint8_t {
        Reading,
        Ready,
        Empty,        // no card in the slot
        Unformatted,  // not a card with saves on it
        Broken,       // a card that cannot be read
    };

    struct Info {
        // Shift-JIS, ends with a zero.
        uint8_t title[65];
        // How many pictures of the icon have been read so far.
        uint8_t icons;
    };

    struct Card {
        State state = State::Reading;
        CardDirectory directory;
        Info info[SAVES];
        // Changes each time the directory is read from the start.
        unsigned generation = 0;
    };

    enum class Operation : uint8_t { None, Copy, Move, Delete, Restore };
    enum class Result : uint8_t {
        None,
        Done,
        NoOtherCard,  // nowhere to copy to
        NoRoom,       // not enough free blocks on the other card
        Exists,       // there is one already
        Damaged,      // there is one already, which is not in the list
        Changed,      // not the card that was on screen
        Removed,      // a card went away half way
        CannotRead,
        CannotWrite,
        NotRemoved,  // the copy of a move is fine, but removing the original failed
    };

    // Call from prepare().
    void prepare(psyqo::GPU &gpu, Tiles &tiles);
    void start();
    // Takes until done() to happen.
    void stop() { m_stop = true; }
    bool done() { return m_coroutine.done(); }

    const Card &card(int slot) const { return m_cards[slot]; }
    static int iconTile(int slot, int save, int frame) { return (slot * SAVES + save) * ICON_FRAMES + frame; }
    static int iconPalette(int slot, int save) { return slot * SAVES + save; }
    static constexpr int TILES = SLOTS * SAVES * ICON_FRAMES;
    static constexpr int PALETTES = SLOTS * SAVES;

    // One at a time. Copies and moves go to the other slot.
    void request(Operation operation, int slot, int save);
    bool busy() const { return m_operation != Operation::None; }
    Result result() const { return m_result; }
    // 0 to 256.
    int progress() const { return m_progress; }

  private:
    using Error = psyqo::MemoryCard::Error;
    using Frame = CardDirectory::Frame;

    static psyqo::MemoryCard::Port port(int slot) { return static_cast<psyqo::MemoryCard::Port>(slot); }
    psyqo::MemoryCard::ReadSectorAwaiter read(int slot, int sector, Frame *frame) {
        return m_device.readSector(port(slot), sector, frame->bytes);
    }

    psyqo::Coroutine<> run();
    psyqo::Coroutine<> watch(int slot);
    psyqo::Coroutine<State> load(int slot);
    psyqo::Coroutine<> loadInfo(int slot);
    psyqo::Coroutine<Result> perform();
    psyqo::Coroutine<Result> checkUnchanged(int slot, const CardDirectory::Writes *except);
    psyqo::Coroutine<Result> checkReplacements(int slot, const uint8_t *blocks, int count);
    psyqo::Coroutine<Result> copy(int from, const CardDirectory::Save *save, int to);
    psyqo::Coroutine<Result> write(int slot, int sector, const Frame *frame);
    psyqo::Coroutine<Result> writeEntries(int slot, const CardDirectory::Writes *writes, int from, int to);

    psyqo::GPU *m_gpu = nullptr;
    Tiles *m_tiles = nullptr;
    psyqo::MemoryCard m_device;
    psyqo::Coroutine<> m_coroutine;
    bool m_stop = false;

    Card m_cards[SLOTS];
    int m_watched[SLOTS] = {};
    struct Retry {
        int looks = 0;  // until the next try
        int pause = 1;  // looks between that one and the one after
    };
    Retry m_retries[SLOTS];

    Operation m_operation = Operation::None;
    Result m_result = Result::None;
    int m_slot = 0;
    int m_save = 0;
    unsigned m_generation = 0;
    int m_progress = 0;

    Frame m_buffer;
    Frame m_readBack;
};

}  // namespace shello
