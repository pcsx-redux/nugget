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

#include "psyqo/advancedpad.hh"
#include "psyqo/primitives/misc.hh"
#include "psyqo/primitives/rectangles.hh"
#include "psyqo/scene.hh"
#include "shello/cards.hh"
#include "shello/cdcheck.hh"
#include "shello/text.hh"
#include "shello/tiles.hh"

namespace shello {

// The memory card manager: the saves of both cards side by side, and what can be
// done with the one under the cursor.
class CardScene final : public psyqo::Scene {
  public:
    CardScene(Text &text, const CDChecker &checker) : m_text(text), m_checker(checker) {}
    // Call from the application's prepare() and createScene().
    void prepare(psyqo::GPU &gpu);
    void init() { m_tiles.init(*m_gpu); }
    bool padConnected() const;
    // True once each time START is pushed.
    bool startPushed();

  private:
    static constexpr int COLUMNS = 5;
    static constexpr int ROWS = 3;
    static constexpr int RECTANGLES = 48;
    static constexpr int TITLE_LENGTH = 32;
    static constexpr int GLYPHS_PER_LINE = 16;

    enum class Mode : uint8_t { Browse, Choose, Confirm, Work, Report };
    using Button = psyqo::AdvancedPad::Button;

    void start(StartReason reason) override;
    void frame() override;

    uint32_t buttons() const;
    void input();
    void browse(uint32_t pushed);
    void choose(uint32_t pushed);
    void setTitle();
    void drawCard(int slot);
    void drawSelection();
    void drawFooter();
    void rectangle(int x, int y, int w, int h, psyqo::Color color);
    void frameAround(int x, int y, int size, psyqo::Color color);
    int saves(int slot) const;
    int places(int slot) const;

    Text &m_text;
    const CDChecker &m_checker;
    Tiles m_tiles;
    Cards m_cards;
    psyqo::AdvancedPad m_pad;
    psyqo::GPU *m_gpu = nullptr;

    Mode m_mode = Mode::Browse;
    bool m_leaving = false;
    int m_slot = 0;
    int m_cursor = 0;
    int m_choice = 0;
    Cards::Operation m_operation = Cards::Operation::None;
    uint32_t m_held = 0;
    int m_repeat = 0;
    unsigned m_frames = 0;

    // What the title on screen belongs to.
    int m_titleSlot = -1;
    int m_titleSave = 0;
    // Plain text if all of it can be written that way, else glyphs in tiles.
    char m_title[TITLE_LENGTH * 2 + 1] = {};
    int m_glyphs = 0;

    unsigned m_parity = 0;
    int m_rectangles = 0;
    psyqo::Fragments::SimpleFragment<psyqo::Prim::FastFill> m_clear[2];
    psyqo::Fragments::SimpleFragment<psyqo::Prim::Rectangle> m_rectangle[2][RECTANGLES];
};

}  // namespace shello
