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

#include "shello/carddirectory.hh"

namespace shello {

static constexpr int OFFSET_SIZE = 4;
static constexpr int OFFSET_NEXT = 8;
static constexpr int OFFSET_NAME = 10;
static constexpr int NAME_LENGTH = 21;  // with its terminator
static constexpr int BLOCK_SIZE = 8192;

static bool sameName(const char *a, const char *b) {
    for (int i = 0; i < NAME_LENGTH; i++) {
        if (a[i] != b[i]) return false;
        if (a[i] == 0) return true;
    }
    return true;
}

static const char *nameOf(const CardDirectory::Frame &frame) {
    return reinterpret_cast<const char *>(frame.bytes + OFFSET_NAME);
}

static uint32_t sizeOf(const CardDirectory::Frame &frame) {
    const uint8_t *p = frame.bytes + OFFSET_SIZE;
    return p[0] | (p[1] << 8) | (p[2] << 16) | (p[3] << 24);
}

uint8_t CardDirectory::checksum(const Frame &frame) {
    uint8_t sum = 0;
    for (int i = 0; i < FRAME_SIZE - 1; i++) sum ^= frame.bytes[i];
    return sum;
}

void CardDirectory::seal(Frame *frame) { frame->bytes[FRAME_SIZE - 1] = checksum(*frame); }

void CardDirectory::setState(int slot, uint8_t state) {
    frames[slot].bytes[0] = state;
    seal(&frames[slot]);
}

void CardDirectory::freeFrame(Frame *frame) {
    for (auto &b : frame->bytes) b = 0;
    frame->bytes[0] = AVAILABLE | FREE;
    frame->bytes[OFFSET_NEXT] = 0xff;
    frame->bytes[OFFSET_NEXT + 1] = 0xff;
    seal(frame);
}

// Collects the blocks of the save that starts in this slot. False unless they all
// have the state they should, and there are as many as the save's size says.
bool CardDirectory::follow(int slot, Save *save) const {
    save->deleted = kind(slot) == AVAILABLE;
    save->name = nameOf(frames[slot]);
    save->count = 0;
    const uint32_t size = sizeOf(frames[slot]);
    const uint32_t expected = (size + BLOCK_SIZE - 1) / BLOCK_SIZE;
    uint16_t seen = 0;
    while (true) {
        if (seen & (1 << slot)) return false;
        seen |= 1 << slot;
        save->blocks[save->count++] = slot + 1;
        const uint8_t *link = frames[slot].bytes + OFFSET_NEXT;
        const uint16_t next = link[0] | (link[1] << 8);
        if (next == 0xffff) break;
        if (next >= capacity - 1) return false;
        slot = next;
        if (!isValid(frames[slot])) return false;
        if ((position(slot) != MIDDLE) && (position(slot) != LAST)) return false;
        // A deletion or a restoration that was cut short leaves blocks of either
        // kind behind a deleted first block.
        if (!save->deleted && (kind(slot) != IN_USE)) return false;
        if (save->deleted && (kind(slot) != IN_USE) && (kind(slot) != AVAILABLE)) return false;
    }
    return save->count == expected;
}

void CardDirectory::parse() {
    m_saveCount = 0;
    m_used = 0;
    m_recoverable = 0;
    Save save;
    // Blocks that more than one save leads to. No such save can be trusted.
    uint16_t shared = 0;
    uint16_t inUse = 0;
    bool unreadable = false;
    for (int pass = 0; pass < 2; pass++) {
        for (int slot = 0; slot < capacity - 1; slot++) {
            // An unreadable entry may belong to something. Its block stays as it is.
            if (!isValid(frames[slot])) {
                m_used |= 1 << slot;
                unreadable = true;
                continue;
            }
            if (kind(slot) == IN_USE) inUse |= 1 << slot;
            if (frames[slot].bytes[0] != (IN_USE | FIRST)) continue;
            const bool whole = follow(slot, &save);
            uint16_t blocks = 0;
            for (int i = 0; i < save.count; i++) blocks |= 1 << (save.blocks[i] - 1);
            if (pass == 0) {
                shared |= m_used & blocks;
                m_used |= blocks;
            } else if (whole && ((blocks & shared) == 0)) {
                m_saves[m_saveCount++] = save;
            }
        }
    }
    // A save with a broken chain is left alone, along with everything it may lead
    // to: whatever its entries point at, and with an unreadable entry around, any
    // block that says it is in use.
    if (unreadable) m_used |= inUse;
    for (uint16_t before = 0; before != m_used;) {
        before = m_used;
        for (int slot = 0; slot < capacity - 1; slot++) {
            if (((m_used & (1 << slot)) == 0) || !isValid(frames[slot])) continue;
            const uint8_t *link = frames[slot].bytes + OFFSET_NEXT;
            const uint16_t next = link[0] | (link[1] << 8);
            if (next < capacity - 1) m_used |= 1 << next;
        }
    }

    // When two deleted saves lead to the same block, only the later one still has
    // its data there, and nothing says which one that is.
    uint16_t claimed = 0;
    uint16_t contested = 0;
    for (int pass = 0; pass < 2; pass++) {
        for (int slot = 0; slot < capacity - 1; slot++) {
            if (!isValid(frames[slot]) || (frames[slot].bytes[0] != (AVAILABLE | FIRST))) continue;
            if (nameOf(frames[slot])[0] == 0) continue;
            const bool whole = follow(slot, &save);
            uint16_t blocks = 0;
            for (int i = 0; i < save.count; i++) blocks |= 1 << (save.blocks[i] - 1);
            if (pass == 0) {
                contested |= claimed & blocks;
                claimed |= blocks;
            } else if (whole && ((blocks & (contested | m_used)) == 0)) {
                m_saves[m_saveCount++] = save;
                m_recoverable |= blocks;
            }
        }
    }
}

int CardDirectory::freeBlocks() const {
    int count = 0;
    for (int slot = 0; slot < capacity - 1; slot++) {
        if ((m_used & (1 << slot)) == 0) count++;
    }
    return count;
}

const CardDirectory::Save *CardDirectory::find(const char *name) const {
    for (int i = 0; i < m_saveCount; i++) {
        if (!m_saves[i].deleted && sameName(m_saves[i].name, name)) return &m_saves[i];
    }
    return nullptr;
}

bool CardDirectory::isTaken(const char *name) const {
    for (int slot = 0; slot < capacity - 1; slot++) {
        if (isValid(frames[slot]) && (frames[slot].bytes[0] == (IN_USE | FIRST)) &&
            sameName(nameOf(frames[slot]), name)) {
            return true;
        }
    }
    return false;
}

void CardDirectory::remove(const Save &save, Writes *writes) {
    // The links stay, which is what makes the save recoverable.
    for (int i = 0; i < save.count; i++) {
        const int slot = save.blocks[i] - 1;
        setState(slot, AVAILABLE | position(slot));
        writes->add(slot);
    }
}

bool CardDirectory::restore(const Save &save, Writes *writes) {
    if (isTaken(save.name)) return false;
    for (int i = save.count - 1; i >= 0; i--) {
        const int slot = save.blocks[i] - 1;
        setState(slot, IN_USE | position(slot));
        writes->add(slot);
    }
    return true;
}

bool CardDirectory::insert(const Save &save, const Frame &first, uint8_t *blocks, Writes *writes) {
    if (isTaken(save.name) || (freeBlocks() < save.count)) return false;

    // Blocks that hold nothing go first, so that deleted saves stay recoverable
    // for as long as there is other room.
    uint16_t chosen = 0;
    int count = 0;
    for (int pass = 0; pass < 2; pass++) {
        for (int slot = 0; (slot < capacity - 1) && (count < save.count); slot++) {
            const uint16_t bit = 1 << slot;
            if ((m_used | chosen) & bit) continue;
            if ((pass == 0) && (m_recoverable & bit)) continue;
            chosen |= bit;
            count++;
        }
    }

    // Any other entry with a link into a block about to be reused has to let go of
    // it first: the BIOS follows such links, and would free the new save with it.
    for (int slot = 0; slot < capacity - 1; slot++) {
        const uint16_t bit = 1 << slot;
        if ((m_used & bit) || (frames[slot].bytes[0] == (AVAILABLE | FREE))) continue;
        const uint8_t *link = frames[slot].bytes + OFFSET_NEXT;
        const uint16_t next = link[0] | (link[1] << 8);
        const bool dangling = (next < SLOTS) && (chosen & (1 << next));
        if (!dangling && !(chosen & bit)) continue;
        freeFrame(&frames[slot]);
        writes->add(slot);
    }
    writes->beforeData = writes->count;

    // Low to high, the way the BIOS lays a save out.
    int n = 0;
    for (int slot = 0; slot < capacity - 1; slot++) {
        if (chosen & (1 << slot)) blocks[n++] = slot + 1;
    }
    for (int i = count - 1; i >= 0; i--) {
        const int slot = blocks[i] - 1;
        auto &frame = frames[slot];
        freeFrame(&frame);
        if (i == 0) {
            for (int b = OFFSET_SIZE; b < FRAME_SIZE - 1; b++) frame.bytes[b] = first.bytes[b];
        }
        const int next = i == count - 1 ? 0xffff : blocks[i + 1] - 1;
        frame.bytes[OFFSET_NEXT] = next;
        frame.bytes[OFFSET_NEXT + 1] = next >> 8;
        setState(slot, IN_USE | (i == 0 ? FIRST : i == count - 1 ? LAST : MIDDLE));
        writes->add(slot);
    }
    return true;
}

}  // namespace shello
