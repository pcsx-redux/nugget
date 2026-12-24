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

namespace shello {

// The first pad of either port, whichever is there.
class Pads {
  public:
    using Button = psyqo::AdvancedPad::Button;
    static constexpr uint32_t bit(Button button) { return 1 << button; }

    // Call from prepare().
    void prepare() { m_pad.initialize(); }
    bool connected() const { return m_pad.isPadConnected(FIRST) || m_pad.isPadConnected(SECOND); }
    uint32_t held() const {
        uint32_t held = 0;
        for (auto pad : {FIRST, SECOND}) {
            if (m_pad.isPadConnected(pad)) held |= uint16_t(~m_pad.getHalfword(pad, 1));
        }
        return held;
    }
    // What went down since the last call. Call it once per frame.
    uint32_t pushed() {
        const auto now = held();
        const auto pushed = now & ~m_last;
        m_last = now;
        return pushed;
    }

  private:
    static constexpr auto FIRST = psyqo::AdvancedPad::Pad::Pad1a;
    static constexpr auto SECOND = psyqo::AdvancedPad::Pad::Pad2a;
    psyqo::AdvancedPad m_pad;
    uint32_t m_last = 0;
};

}  // namespace shello
