/*

MIT License

Copyright (c) 2027 PCSX-Redux authors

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

#include <stdint.h>

#include "psyqo/simplepad.hh"
#include "snitch_all.hpp"

using psyqo::SimplePad;

// What the BIOS writes of a pad comes first in the object: the status and the type, then the buttons.
TEST_CASE("SimplePad: no button is pressed on a pad that is gone") {
    SimplePad pad;
    auto data = reinterpret_cast<volatile uint16_t*>(&pad);
    data[0] = 0x4100;
    data[1] = 0xbfff;
    REQUIRE(pad.isPadConnected(SimplePad::Pad1));
    REQUIRE(pad.isButtonPressed(SimplePad::Pad1, SimplePad::Cross));
    REQUIRE_FALSE(pad.isButtonPressed(SimplePad::Pad1, SimplePad::Start));
    // Unplugged with the button down, only the status changes.
    data[0] = 0x41ff;
    REQUIRE_FALSE(pad.isPadConnected(SimplePad::Pad1));
    REQUIRE_FALSE(pad.isButtonPressed(SimplePad::Pad1, SimplePad::Cross));
}
