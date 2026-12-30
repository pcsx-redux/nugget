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

#include "shello/playerscene.hh"

#include "common/hardware/spu.h"
#include "psyqo/gte-kernels.hh"
#include "psyqo/gte-registers.hh"
#include "psyqo/soft-math.hh"

namespace shello {

using namespace psyqo::timer_literals;
using namespace psyqo::trig_literals;

static constexpr psyqo::Color c_background = {{.r = 0, .g = 24, .b = 36}};
static constexpr psyqo::Color c_low = {{.r = 0, .g = 74, .b = 104}};
static constexpr psyqo::Color c_middle = {{.r = 92, .g = 200, .b = 196}};
static constexpr psyqo::Color c_high = {{.r = 255, .g = 255, .b = 236}};
static constexpr psyqo::Color c_text = {{.r = 156, .g = 220, .b = 218}};
static constexpr psyqo::Color c_dim = {{.r = 78, .g = 122, .b = 130}};
static constexpr psyqo::Color c_white = {{.r = 255, .g = 255, .b = 255}};

// World units. The landscape is 992 wide and 920 deep, and seen from above.
static constexpr int COLUMN_STEP = 32;
static constexpr int ROW_STEP = 40;
static constexpr int MAX_HEIGHT = 200;

static constexpr int SKIP_SECONDS = 10;

static uint8_t mix(uint8_t from, uint8_t to, unsigned t) { return from + ((int(to) - from) * int(t) >> 8); }

static psyqo::Color mix(psyqo::Color from, psyqo::Color to, unsigned t) {
    return {{.r = mix(from.r, to.r, t), .g = mix(from.g, to.g, t), .b = mix(from.b, to.b, t)}};
}

void PlayerScene::start(StartReason reason) {
    m_open = m_leaving = false;
    __builtin_memset(m_heights, 0, sizeof(m_heights));
    m_sound.pause(gpu());
    m_checker.borrow();

    using namespace psyqo;
    GTE::clear<GTE::Register::TRX, GTE::Unsafe>();
    GTE::write<GTE::Register::TRY, GTE::Unsafe>(260);
    GTE::write<GTE::Register::TRZ, GTE::Unsafe>(760);
    GTE::write<GTE::Register::OFX, GTE::Unsafe>(FixedPoint<16>(320.0).raw());
    GTE::write<GTE::Register::OFY, GTE::Unsafe>(FixedPoint<16>(236.0).raw());
    GTE::write<GTE::Register::H, GTE::Unsafe>(360);
    auto tilt = SoftMath::generateRotationMatrix33(-0.25_pi, SoftMath::Axis::X, m_trig);
    GTE::writeUnsafe<GTE::PseudoRegister::Rotation>(tilt);
    // Half of the capture buffer lasts 5.8 ms.
    m_timer = gpu().armPeriodicTimer(1_ms, [this](uint32_t) {
        if (m_open) m_capture.poll();
    });
}

void PlayerScene::teardown(TearDownReason reason) {
    gpu().cancelTimer(m_timer);
    // The disc's sound off, and the shell's back on.
    SPU_CTRL &= ~1;
    m_checker.giveBack(m_open && m_player.failed());
    m_sound.resume(gpu());
}

void PlayerScene::input() {
    using Button = Pads::Button;
    constexpr auto bit = Pads::bit;
    const auto pushed = m_pads.pushed();
    if (m_leaving) return;
    if (pushed & bit(Button::Triangle)) m_leaving = true;
    if (!m_open || (m_player.tracks() == 0)) return;
    if (pushed & (bit(Button::Cross) | bit(Button::Circle) | bit(Button::Start))) m_player.toggle();
    if (pushed & bit(Button::Left)) m_player.previous();
    if (pushed & bit(Button::Right)) m_player.next();
    if (pushed & bit(Button::L1)) m_player.skip(-SKIP_SECONDS);
    if (pushed & bit(Button::R1)) m_player.skip(SKIP_SECONDS);
}

void PlayerScene::addRow() {
    uint16_t bands[Spectrum::BANDS];
    const auto window = m_capture.window();
    Spectrum::computeBands(window, bands);
    m_head = (m_head + ROWS - 1) % ROWS;
    const bool silent = !m_player.playing();
    for (unsigned c = 0; c < COLUMNS; c++) {
        const unsigned height = silent ? 0 : bands[c] >> 6;
        m_heights[m_head][c] = height > MAX_HEIGHT ? MAX_HEIGHT : height;
    }
}

void PlayerScene::project() {
    using namespace psyqo;
    for (unsigned i = 0; i < VERTICES; i += 3) {
        uint32_t xy[3];
        uint16_t z[3];
        for (unsigned k = 0; k < 3; k++) {
            const unsigned age = (i + k) / COLUMNS;
            const unsigned c = (i + k) % COLUMNS;
            const int height = m_heights[(m_head + age) % ROWS][c];
            const int x = int(c) * COLUMN_STEP - int(COLUMNS - 1) * COLUMN_STEP / 2;
            xy[k] = uint16_t(x) | (uint32_t(-height) << 16);
            z[k] = age * ROW_STEP;
            // Brighter the higher, and darker the further.
            const unsigned t = height * 511 / MAX_HEIGHT;
            const auto color = t < 256 ? mix(c_low, c_middle, t) : mix(c_middle, c_high, t - 256);
            m_colors[i + k] = mix(color, c_background, age * 10);
        }
        GTE::write<GTE::Register::VXY0, GTE::Unsafe>(xy[0]);
        GTE::write<GTE::Register::VZ0, GTE::Unsafe>(z[0]);
        GTE::write<GTE::Register::VXY1, GTE::Unsafe>(xy[1]);
        GTE::write<GTE::Register::VZ1, GTE::Unsafe>(z[1]);
        GTE::write<GTE::Register::VXY2, GTE::Unsafe>(xy[2]);
        GTE::write<GTE::Register::VZ2, GTE::Safe>(z[2]);
        GTE::Kernels::rtpt();
        GTE::read<GTE::Register::SXY0>(&m_screen[i].packed);
        GTE::read<GTE::Register::SXY1>(&m_screen[i + 1].packed);
        GTE::read<GTE::Register::SXY2>(&m_screen[i + 2].packed);
    }
}

void PlayerScene::drawLandscape() {
    const auto parity = gpu().getParity();
    auto &table = m_table[parity];
    unsigned quads = 0;
    for (unsigned age = 0; age < ROWS - 1; age++) {
        for (unsigned c = 0; c < COLUMNS - 1; c++) {
            const unsigned a = age * COLUMNS + c;
            const unsigned b = a + 1;
            const unsigned d = a + COLUMNS;
            const unsigned e = d + 1;
            auto &quad = m_quads[parity][quads++];
            quad.primitive.setPointA(m_screen[a]);
            quad.primitive.setPointB(m_screen[b]);
            quad.primitive.setPointC(m_screen[d]);
            quad.primitive.setPointD(m_screen[e]);
            quad.primitive.setColorA(m_colors[a]);
            quad.primitive.setColorB(m_colors[b]);
            quad.primitive.setColorC(m_colors[d]);
            quad.primitive.setColorD(m_colors[e]);
            quad.primitive.setOpaque();
            table.insert(quad, age);
        }
    }
    gpu().chain(table);
}

void PlayerScene::drawText() {
    auto number = [](char *to, int value) {
        to[0] = '0' + (value / 10) % 10;
        to[1] = '0' + value % 10;
        to[2] = 0;
    };
    m_text.begin(gpu());
    if (!m_open || (m_player.tracks() == 0)) {
        m_text.print("MUSIC CD", 40, 36, 2, c_white);
    } else {
        char line[16] = "TRACK 00";
        number(line + 6, m_player.track());
        m_text.print(line, 40, 36, 4, c_white);
        const int seconds = m_player.seconds();
        number(line, seconds / 60);
        line[2] = ':';
        number(line + 3, seconds % 60);
        m_text.print(line, 440, 36, 4, m_player.playing() ? c_white : c_dim);
        __builtin_memcpy(line, "of 00", 6);
        number(line + 3, m_player.tracks());
        m_text.print(line, 40, 104, 2, c_dim);
        if (!m_player.playing()) m_text.print("paused", 504, 104, 2, c_dim);
    }
    m_text.print("X: play, pause   LEFT, RIGHT: track", 40, 384, 2, c_text);
    m_text.print("L1, R1: 10 seconds   TRIANGLE: back", 40, 420, 2, c_text);
}

void PlayerScene::frame() {
    input();
    if (!m_open) {
        // In the emulator the disc can turn into another one.
        if (m_leaving || m_checker.isSuccess()) {
            popScene();
            return;
        }
        if (m_checker.lent()) {
            m_open = true;
            // This one talks to the drive's registers, and has to come first.
            m_capture.prepare();
            m_player.open(m_checker.device());
        }
    } else {
        if (m_player.failed()) m_leaving = true;
        if (m_leaving) m_player.close();
        m_player.update();
        if (m_leaving && m_player.idle()) {
            popScene();
            return;
        }
        addRow();
    }

    auto &clear = m_clear[gpu().getParity()];
    gpu().getNextClear(clear.primitive, c_background);
    gpu().chain(clear);
    project();
    drawLandscape();
    drawText();
}

}  // namespace shello
