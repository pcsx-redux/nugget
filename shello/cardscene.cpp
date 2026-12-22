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

#include "shello/cardscene.hh"

#include "common/syscalls/syscalls.h"

namespace shello {

static constexpr psyqo::Color c_background = {{.r = 0, .g = 40, .b = 58}};
static constexpr psyqo::Color c_cell = {{.r = 0, .g = 58, .b = 82}};
static constexpr psyqo::Color c_text = {{.r = 156, .g = 220, .b = 218}};
static constexpr psyqo::Color c_dim = {{.r = 78, .g = 122, .b = 130}};
static constexpr psyqo::Color c_white = {{.r = 255, .g = 255, .b = 255}};
static constexpr psyqo::Color c_warning = {{.r = 255, .g = 176, .b = 144}};
static constexpr psyqo::Color c_fullTile = {{.r = 128, .g = 128, .b = 128}};
static constexpr psyqo::Color c_dimTile = {{.r = 40, .g = 40, .b = 40}};

static constexpr int LEFT = 40;
static constexpr int CARD_WIDTH = 296;
static constexpr int GRID_TOP = 80;
static constexpr int ICON_SCALE = 3;
static constexpr int ICON = Tiles::SIZE * ICON_SCALE;
static constexpr int PITCH = 54;

static constexpr int FIRST_GLYPH = Cards::TILES;
static constexpr int GLYPH_PALETTE = Cards::PALETTES;

// Frames before a direction that is held repeats, and between repeats.
static constexpr int REPEAT_DELAY = 20;
static constexpr int REPEAT_RATE = 6;

static constexpr uint32_t bit(psyqo::AdvancedPad::Button button) { return 1 << button; }

// Two-byte characters that have an ASCII twin, other than letters and digits.
struct Twin {
    uint8_t low;
    char ascii;
};
static constexpr Twin c_twins[] = {
    {0x40, ' '}, {0x43, ','}, {0x44, '.'}, {0x46, ':'}, {0x47, ';'}, {0x48, '?'}, {0x49, '!'},
    {0x51, '_'}, {0x5d, '-'}, {0x5e, '/'}, {0x60, '~'}, {0x62, '|'}, {0x65, '`'}, {0x66, '\''},
    {0x67, '"'}, {0x68, '"'}, {0x69, '('}, {0x6a, ')'}, {0x6d, '['}, {0x6e, ']'}, {0x6f, '{'},
    {0x70, '}'}, {0x7b, '+'}, {0x7c, '-'}, {0x81, '='}, {0x83, '<'}, {0x84, '>'}, {0x90, '$'},
    {0x93, '%'}, {0x94, '#'}, {0x95, '&'}, {0x96, '*'}, {0x97, '@'},
};

// 0 when there is none.
static char toASCII(uint16_t code) {
    if (code < 0x100) return (code >= 0x20) && (code < 0x7f) ? code : 0;
    if ((code >= 0x824f) && (code <= 0x8258)) return code - 0x824f + '0';
    if ((code >= 0x8260) && (code <= 0x8279)) return code - 0x8260 + 'A';
    if ((code >= 0x8281) && (code <= 0x829a)) return code - 0x8281 + 'a';
    if ((code >> 8) != 0x81) return 0;
    for (auto &twin : c_twins) {
        if (twin.low == (code & 0xff)) return twin.ascii;
    }
    return 0;
}

static bool isLead(uint8_t c) { return ((c >= 0x81) && (c < 0xa0)) || ((c >= 0xe0) && (c < 0xfd)); }

static int append(char *to, int at, const char *from) {
    while (*from) to[at++] = *from++;
    to[at] = 0;
    return at;
}

static int appendNumber(char *to, int at, int number) {
    if (number >= 10) to[at++] = '0' + number / 10;
    to[at++] = '0' + number % 10;
    to[at] = 0;
    return at;
}

static const char *describe(Cards::Result result) {
    using Result = Cards::Result;
    switch (result) {
        case Result::None:
        case Result::Done:
            break;
        case Result::NoOtherCard:
            return "There is no card to copy it to.";
        case Result::NoRoom:
            return "The other card is too full.";
        case Result::Exists:
            return "That card already has this save.";
        case Result::Changed:
            return "The card changed. Nothing was done.";
        case Result::Removed:
            return "The card was taken out too early.";
        case Result::CannotRead:
            return "The card cannot be read.";
        case Result::CannotWrite:
            return "The card cannot be written.";
        case Result::NotRemoved:
            return "Copied, but not removed cleanly.";
    }
    return "Done.";
}

static const char *nameOf(Cards::Operation operation) {
    using Operation = Cards::Operation;
    switch (operation) {
        case Operation::None:
            break;
        case Operation::Copy:
            return "COPY";
        case Operation::Move:
            return "MOVE";
        case Operation::Delete:
            return "DELETE";
        case Operation::Restore:
            return "BRING BACK";
    }
    return "";
}

void CardScene::prepare(psyqo::GPU &gpu) {
    m_gpu = &gpu;
    m_cards.prepare(gpu, m_tiles);
    m_pad.initialize();
}

uint32_t CardScene::buttons() const {
    using Pad = psyqo::AdvancedPad::Pad;
    uint32_t held = 0;
    for (auto pad : {Pad::Pad1a, Pad::Pad2a}) {
        if (m_pad.isPadConnected(pad)) held |= uint16_t(~m_pad.getHalfword(pad, 1));
    }
    return held;
}

bool CardScene::padConnected() const {
    using Pad = psyqo::AdvancedPad::Pad;
    return m_pad.isPadConnected(Pad::Pad1a) || m_pad.isPadConnected(Pad::Pad2a);
}

bool CardScene::startPushed() {
    const auto held = buttons();
    const bool pushed = (held & ~m_held) & bit(Button::Start);
    m_held = held;
    return pushed;
}

void CardScene::start(StartReason reason) {
    m_mode = Mode::Browse;
    m_leaving = false;
    m_titleSlot = -1;
    m_tiles.changePalette(GLYPH_PALETTE) = {.colors = {0, 0x7fff}};
    m_cards.start();
}

int CardScene::saves(int slot) const {
    const auto &card = m_cards.card(slot);
    return card.state == Cards::State::Ready ? card.directory.saveCount() : 0;
}

// One for each save, and one for each free block.
int CardScene::places(int slot) const {
    const auto &card = m_cards.card(slot);
    if (card.state != Cards::State::Ready) return COLUMNS * ROWS;
    int places = card.directory.saveCount() + card.directory.freeBlocks();
    // The blocks of a deleted save are free too.
    for (int i = 0; i < card.directory.saveCount(); i++) {
        const auto &save = card.directory.save(i);
        if (save.deleted) places -= save.count;
    }
    return places > 0 ? places : 1;
}

void CardScene::browse(uint32_t pushed) {
    int column = m_cursor % COLUMNS;
    int row = m_cursor / COLUMNS;
    if (pushed & bit(Button::Left)) column--;
    if (pushed & bit(Button::Right)) column++;
    if ((pushed & bit(Button::Up)) && (row > 0)) row--;
    if ((pushed & bit(Button::Down)) && (row < ROWS - 1)) row++;
    if (column < 0) {
        column = m_slot == 0 ? 0 : COLUMNS - 1;
        m_slot = 0;
    } else if ((column == COLUMNS) || ((pushed & bit(Button::Right)) && (row * COLUMNS + column >= places(m_slot)))) {
        column = m_slot == 1 ? column - 1 : 0;
        m_slot = 1;
    }
    m_cursor = row * COLUMNS + column;
    if (m_cursor >= places(m_slot)) m_cursor = places(m_slot) - 1;

    if (pushed & bit(Button::Triangle)) m_leaving = true;
    if ((pushed & (bit(Button::Cross) | bit(Button::Circle))) && (m_cursor < saves(m_slot))) {
        m_mode = Mode::Choose;
        m_choice = 0;
    }
}

void CardScene::choose(uint32_t pushed) {
    using Operation = Cards::Operation;
    // The card may have gone away in the meantime.
    if ((pushed & bit(Button::Triangle)) || (m_cursor >= saves(m_slot))) {
        m_mode = Mode::Browse;
        return;
    }
    const bool deleted = m_cards.card(m_slot).directory.save(m_cursor).deleted;
    const int choices = m_mode == Mode::Confirm ? 2 : deleted ? 1 : 3;
    if ((pushed & bit(Button::Left)) && (m_choice > 0)) m_choice--;
    if ((pushed & bit(Button::Right)) && (m_choice < choices - 1)) m_choice++;
    if (!(pushed & (bit(Button::Cross) | bit(Button::Circle)))) return;
    if (m_mode == Mode::Choose) {
        static constexpr Operation c_operations[] = {Operation::Copy, Operation::Move, Operation::Delete};
        m_operation = deleted ? Operation::Restore : c_operations[m_choice];
        m_choice = 0;
        // Only what takes something away needs a second thought.
        if ((m_operation == Operation::Move) || (m_operation == Operation::Delete)) {
            m_mode = Mode::Confirm;
            return;
        }
    } else if (m_choice == 0) {
        m_mode = Mode::Browse;
        return;
    }
    m_cards.request(m_operation, m_slot, m_cursor);
    m_mode = Mode::Work;
}

void CardScene::input() {
    const uint32_t held = buttons();
    uint32_t pushed = held & ~m_held;
    m_held = held;
    static constexpr uint32_t c_directions =
        bit(Button::Up) | bit(Button::Down) | bit(Button::Left) | bit(Button::Right);
    if ((held & c_directions) == 0 || (pushed & c_directions)) {
        m_repeat = REPEAT_DELAY;
    } else if (--m_repeat == 0) {
        m_repeat = REPEAT_RATE;
        pushed |= held & c_directions;
    }

    // On the way out only a report can still be answered.
    if (m_leaving && (m_mode != Mode::Report)) pushed = 0;

    switch (m_mode) {
        case Mode::Browse:
            browse(pushed);
            break;
        case Mode::Choose:
        case Mode::Confirm:
            choose(pushed);
            break;
        case Mode::Work:
            if (!m_cards.busy()) m_mode = Mode::Report;
            break;
        case Mode::Report:
            if (pushed & ~c_directions) m_mode = Mode::Browse;
            break;
    }
}

void CardScene::rectangle(int x, int y, int w, int h, psyqo::Color color) {
    if (m_rectangles == RECTANGLES) return;
    auto &fragment = m_rectangle[m_parity][m_rectangles++];
    fragment.primitive.setColor(color);
    fragment.primitive.position = {{.x = int16_t(x), .y = int16_t(y)}};
    fragment.primitive.size = {{.x = int16_t(w), .y = int16_t(h)}};
    m_gpu->chain(fragment);
}

void CardScene::frameAround(int x, int y, int size, psyqo::Color color) {
    static constexpr int THICKNESS = 2;
    rectangle(x, y, size, THICKNESS, color);
    rectangle(x, y + size - THICKNESS, size, THICKNESS, color);
    rectangle(x, y, THICKNESS, size, color);
    rectangle(x + size - THICKNESS, y, THICKNESS, size, color);
}

void CardScene::drawCard(int slot) {
    using State = Cards::State;
    const auto &card = m_cards.card(slot);
    const int left = LEFT + slot * CARD_WIDTH;

    char line[24];
    int length = append(line, 0, "CARD ");
    length = appendNumber(line, length, slot + 1);
    m_text.print(line, left, 36, 2, slot == m_slot ? c_white : c_text);
    const char *status = nullptr;
    switch (card.state) {
        case State::Reading:
            status = "reading";
            break;
        case State::Ready:
            length = appendNumber(line, 0, card.directory.freeBlocks());
            length = append(line, length, " free");
            status = line;
            break;
        case State::Empty:
            status = "no card";
            break;
        case State::Unformatted:
            status = "no format";
            break;
        case State::Broken:
            status = "bad card";
            break;
    }
    length = 0;
    while (status[length]) length++;
    m_text.print(status, left + COLUMNS * PITCH - 6 - length * 16, 36, 2, c_dim);

    const int count = saves(slot);
    const int cells = places(slot);
    for (int i = 0; i < cells; i++) {
        const int x = left + (i % COLUMNS) * PITCH;
        const int y = GRID_TOP + (i / COLUMNS) * PITCH;
        if ((i >= count) || (card.info[i].icons == 0)) {
            // A save without a picture still has to look like one.
            rectangle(x, y, ICON, ICON, i < count ? c_dim : c_cell);
        } else {
            const int frame = (m_frames / 16) % card.info[i].icons;
            const auto color = card.directory.save(i).deleted ? c_dimTile : c_fullTile;
            m_tiles.draw(Cards::iconTile(slot, i, frame), Cards::iconPalette(slot, i), x, y, ICON_SCALE, color);
        }
        if ((slot == m_slot) && (i == m_cursor)) {
            const bool bright = (m_mode != Mode::Browse) || (m_frames & 16);
            frameAround(x - 3, y - 3, ICON + 6, bright ? c_white : c_text);
        }
    }
}

// Turns the title of the save under the cursor into something to draw.
void CardScene::setTitle() {
    m_titleSlot = m_slot;
    m_titleSave = m_cursor;
    m_glyphs = 0;
    const auto &card = m_cards.card(m_slot);
    const uint8_t *from = card.info[m_cursor].title;
    uint16_t codes[TITLE_LENGTH * 2];
    int count = 0;
    bool plain = true;
    while (*from) {
        uint16_t code = *from++;
        if (isLead(code) && *from) code = (code << 8) | *from++;
        plain &= toASCII(code) != 0;
        codes[count++] = code;
    }
    // Some titles are padded with spaces.
    while ((count > 0) && (toASCII(codes[count - 1]) == ' ')) count--;
    if (plain) {
        for (int i = 0; i < count; i++) m_title[i] = toASCII(codes[i]);
        m_title[count] = 0;
        return;
    }
    if (count > TITLE_LENGTH) count = TITLE_LENGTH;
    m_glyphs = count;
    for (int i = 0; i < count; i++) {
        uint16_t code = codes[i];
        // The font has two-byte characters only.
        if ((code >= '0') && (code <= '9')) code += 0x824f - '0';
        if ((code >= 'A') && (code <= 'Z')) code += 0x8260 - 'A';
        if ((code >= 'a') && (code <= 'z')) code += 0x8281 - 'a';
        auto &pixels = m_tiles.change(FIRST_GLYPH + i);
        const uint8_t *glyph = syscall_Krom2RawAdd(code);
        const bool exists = glyph != reinterpret_cast<const uint8_t *>(-1);
        for (int y = 0; y < Tiles::SIZE; y++) {
            for (int half = 0; half < 2; half++) {
                const uint8_t bits = exists && (y < 15) ? *glyph++ : 0;
                uint32_t word = 0;
                for (int x = 0; x < 8; x++) {
                    if (bits & (0x80 >> x)) word |= 1 << (x * 4);
                }
                pixels.words[y * 2 + half] = word;
            }
        }
    }
}

void CardScene::drawSelection() {
    const auto &card = m_cards.card(m_slot);
    if (m_cursor >= saves(m_slot)) {
        m_titleSlot = -1;
        return;
    }
    const auto &save = card.directory.save(m_cursor);
    if (card.info[m_cursor].title[0] == 0) {
        m_titleSlot = -1;
    } else {
        if ((m_titleSlot != m_slot) || (m_titleSave != m_cursor)) setTitle();
        if (m_glyphs == 0) {
            // A title in one-byte characters can take two lines.
            static constexpr int LINE = 35;
            char first[LINE + 1];
            int length = 0;
            for (; (length < LINE) && m_title[length]; length++) first[length] = m_title[length];
            first[length] = 0;
            m_text.print(first, LEFT, 256, 2, c_white);
            if (m_title[length]) m_text.print(m_title + length, LEFT, 288, 2, c_white);
        } else {
            for (int i = 0; i < m_glyphs; i++) {
                m_tiles.draw(FIRST_GLYPH + i, GLYPH_PALETTE, LEFT + (i % GLYPHS_PER_LINE) * 34,
                             252 + (i / GLYPHS_PER_LINE) * 34, 2, c_fullTile);
            }
        }
    }

    char line[40];
    int length = 0;
    for (; (length < 20) && save.name[length]; length++) line[length] = save.name[length];
    while (length < 21) line[length++] = ' ';
    length = appendNumber(line, length, save.count);
    append(line, length, save.count == 1 ? " block" : " blocks");
    m_text.print(line, LEFT, 326, 2, c_dim);
}

void CardScene::drawFooter() {
    static constexpr int TOP = 372;
    static constexpr int BOTTOM = 418;
    const char *hint = "X: choose   TRIANGLE: back";
    switch (m_mode) {
        case Mode::Browse:
            if (m_cursor >= saves(m_slot)) {
                hint = "TRIANGLE: back";
            } else if (m_cards.card(m_slot).directory.save(m_cursor).deleted) {
                m_text.print("Deleted, but still complete.", LEFT, TOP, 2, c_text);
            }
            break;
        case Mode::Choose:
        case Mode::Confirm: {
            using Operation = Cards::Operation;
            const char *choices[3] = {nameOf(Operation::Copy), nameOf(Operation::Move), nameOf(Operation::Delete)};
            int count = 3;
            int x = LEFT;
            if (m_mode == Mode::Confirm) {
                const char *question = m_operation == Operation::Move ? "Move this save?" : "Delete this save?";
                m_text.print(question, LEFT, TOP, 2, c_warning);
                x += 320;
                choices[0] = "NO";
                choices[1] = "YES";
                count = 2;
            } else if (m_cards.card(m_slot).directory.save(m_cursor).deleted) {
                choices[0] = nameOf(Operation::Restore);
                count = 1;
            }
            for (int i = 0; i < count; i++) {
                int width = 0;
                for (const char *c = choices[i]; *c; c++) width += Text::GLYPH_WIDTH * 2;
                if (i == m_choice) rectangle(x - 6, TOP - 1, width + 12, 34, c_dim);
                m_text.print(choices[i], x, TOP, 2, i == m_choice ? c_white : c_text);
                x += width + 40;
            }
            break;
        }
        case Mode::Work: {
            m_text.print("Do not take the cards out.", LEFT, TOP, 2, c_warning);
            const int width = COLUMNS * PITCH * 2;
            rectangle(LEFT, BOTTOM + 8, width, 12, c_cell);
            const int done = m_cards.progress() * width / 256;
            if (done) rectangle(LEFT, BOTTOM + 8, done, 12, c_text);
            hint = nullptr;
            break;
        }
        case Mode::Report: {
            const auto result = m_cards.result();
            m_text.print(describe(result), LEFT, TOP, 2, result == Cards::Result::Done ? c_white : c_warning);
            hint = "X: go on";
            break;
        }
    }
    if (hint) m_text.print(hint, LEFT, BOTTOM, 2, c_dim);
}

void CardScene::frame() {
    m_frames++;
    input();
    // Somebody put a game in.
    if (m_checker.isSuccess()) m_leaving = true;
    // Bad news stays until somebody has seen it.
    const bool news = (m_mode == Mode::Report) && (m_cards.result() != Cards::Result::Done);
    if (m_leaving && (m_mode != Mode::Work) && !news) {
        m_cards.stop();
        if (m_cards.done()) {
            popScene();
            return;
        }
    }

    m_parity = m_gpu->getParity();
    m_rectangles = 0;
    m_gpu->getNextClear(m_clear[m_parity].primitive, c_background);
    m_gpu->chain(m_clear[m_parity]);
    m_tiles.begin(*m_gpu);
    m_text.begin(*m_gpu);
    for (int slot = 0; slot < Cards::SLOTS; slot++) drawCard(slot);
    drawSelection();
    drawFooter();
}

}  // namespace shello
