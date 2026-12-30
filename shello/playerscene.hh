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

#include "psyqo/examples/cdda-waterfall/spectrum.hh"
#include "psyqo/examples/cdda-waterfall/spu-capture.hh"
#include "psyqo/fragments.hh"
#include "psyqo/ordering-table.hh"
#include "psyqo/primitives/misc.hh"
#include "psyqo/primitives/quads.hh"
#include "psyqo/scene.hh"
#include "psyqo/trigonometry.hh"
#include "shello/cdcheck.hh"
#include "shello/cdplayer.hh"
#include "shello/pads.hh"
#include "shello/sound.hh"
#include "shello/text.hh"

namespace shello {

// Plays a music disc, over a landscape made out of its sound: each frame adds a
// row of frequency bands at the front, and the older ones move away.
class PlayerScene final : public psyqo::Scene {
  public:
    PlayerScene(Text &text, Pads &pads, CDChecker &checker, Sound &sound)
        : m_text(text), m_pads(pads), m_checker(checker), m_sound(sound) {}

  private:
    static constexpr unsigned COLUMNS = Spectrum::BANDS;
    static constexpr unsigned ROWS = 24;
    static constexpr unsigned VERTICES = COLUMNS * ROWS;
    static constexpr unsigned QUADS = (COLUMNS - 1) * (ROWS - 1);
    static_assert(VERTICES % 3 == 0, "the landscape is projected three vertices at a time");

    void start(StartReason reason) override;
    void frame() override;
    void teardown(TearDownReason reason) override;

    void input();
    void addRow();
    void project();
    void drawLandscape();
    void drawText();

    Text &m_text;
    Pads &m_pads;
    CDChecker &m_checker;
    Sound &m_sound;
    CDPlayer m_player;
    SpuCapture m_capture;
    psyqo::Trig<> m_trig;
    uintptr_t m_timer = 0;
    bool m_open = false;
    bool m_leaving = false;

    // A ring of rows. m_head is the one at the front.
    uint8_t m_heights[ROWS][COLUMNS];
    unsigned m_head = 0;
    psyqo::Vertex m_screen[VERTICES];
    psyqo::Color m_colors[VERTICES];

    psyqo::OrderingTable<ROWS> m_table[2];
    psyqo::Fragments::SimpleFragment<psyqo::Prim::FastFill> m_clear[2];
    psyqo::Fragments::SimpleFragment<psyqo::Prim::GouraudQuad> m_quads[2][QUADS];
};

}  // namespace shello
