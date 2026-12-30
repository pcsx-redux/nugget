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

namespace shello {

// The directory of a memory card, held in memory: what is on the card, and which
// directory frames to write, in which order, to change that. No I/O here, so the
// tests can stop a change after any write and look at what is left.
//
// The order is what keeps a card safe when the power goes out half way through.
// A save exists from the moment its first entry says "in use, first block", and
// that one is always written last when a save appears, and first when it goes
// away. In between there are only entries nothing refers to.
class CardDirectory {
  public:
    static constexpr int SLOTS = 15;
    static constexpr int FRAME_SIZE = 128;

    struct Frame {
        alignas(4) uint8_t bytes[FRAME_SIZE];
    };

    struct Save {
        uint8_t blocks[SLOTS];  // 1 to 15, in the order of the data
        uint8_t count;
        bool deleted;  // gone from the directory, with all of its blocks still there
        const char *name;
    };

    // Directory slots to write, as indices into frames, in this order.
    struct Writes {
        uint8_t slots[SLOTS * 2];
        uint8_t count = 0;
        // The first few get freeFrame() instead of what frames holds, and have to
        // be on the card before the data goes there.
        uint8_t beforeData = 0;
        void add(int slot) { slots[count++] = slot; }
    };

    // Frame n is the directory entry of block n + 1. Fill these in from sectors
    // 1 to 15 of the card, then call parse().
    Frame frames[SLOTS];
    // Blocks on the card, block 0 included. Some cards have 8.
    int capacity = SLOTS + 1;

    void parse();
    int saveCount() const { return m_saveCount; }
    const Save &save(int i) const { return m_saves[i]; }
    int freeBlocks() const;
    // Finds a save which is not deleted.
    const Save *find(const char *name) const;
    // Counts the saves that parse() left out too, because their blocks make no
    // sense. A game that looks for the name would find that one, or either.
    bool isTaken(const char *name) const;

    // Each of these changes frames, and says what to write. The saves are stale
    // afterwards, until the next parse().
    void remove(const Save &save, Writes *writes);
    // False if the name is taken by now.
    bool restore(const Save &save, Writes *writes);
    // Makes room for a save from another card, given its first directory entry.
    // Its data goes in blocks. False if there is not enough room, or if the name
    // is taken.
    bool insert(const Save &save, const Frame &first, uint8_t *blocks, Writes *writes);

    static void freeFrame(Frame *frame);
    static bool isValid(const Frame &frame) { return checksum(frame) == frame.bytes[FRAME_SIZE - 1]; }

  private:
    enum : uint8_t { IN_USE = 0x50, AVAILABLE = 0xa0 };
    enum : uint8_t { FREE = 0, FIRST = 1, MIDDLE = 2, LAST = 3 };

    static uint8_t checksum(const Frame &frame);
    static void seal(Frame *frame);
    uint8_t kind(int slot) const { return frames[slot].bytes[0] & 0xf0; }
    uint8_t position(int slot) const { return frames[slot].bytes[0] & 0x0f; }
    void setState(int slot, uint8_t state);
    bool follow(int slot, Save *save) const;

    Save m_saves[SLOTS];
    int m_saveCount = 0;
    // Bit n for block n + 1: not to be touched, or part of a save that can come back.
    uint16_t m_used = 0;
    uint16_t m_recoverable = 0;
};

}  // namespace shello
