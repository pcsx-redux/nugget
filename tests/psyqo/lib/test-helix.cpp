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

#include "psyqo/helix-selector.hh"
#include "psyqo/trigonometry.hh"
#include "snitch_all.hpp"

using namespace psyqo;

static Trig<> trig;

// --- the item under the cursor is the one that activates ---

TEST_CASE("HelixSelector activates the item under the cursor") {
    HelixSelector h;
    HelixSelector::Config c;  // itemsPerTurn = 20
    unsigned activated = 99;
    h.setup(40, c);
    h.setOnEvent([&](HelixSelector::Event e) {
        if (e.type == HelixSelector::Event::Activated) activated = e.index;
    });
    h.activate();
    REQUIRE(activated == 0);
    REQUIRE(h.currentIndex() == 0);
}

TEST_CASE("HelixSelector settles onto the stepped item") {
    for (int32_t step : {1, 2, 5, -1, -5}) {
        HelixSelector h;
        HelixSelector::Config c;
        unsigned activated = 99;
        h.setup(40, c);
        h.setOnEvent([&](HelixSelector::Event e) {
            if (e.type == HelixSelector::Event::Activated) activated = e.index;
        });
        h.step(step);
        for (int i = 0; i < 200; i++) h.update(trig);
        unsigned want = unsigned((step + 40) % 40);
        REQUIRE(h.currentIndex() == want);
        h.activate();
        REQUIRE(activated == want);
    }
}

// --- an item and the one a full turn away share a spoke exactly ---

TEST_CASE("HelixSelector cursor angle is exact at whole laps") {
    for (unsigned n : {8u, 14u, 20u, 48u}) {
        HelixSelector h;
        HelixSelector::Config c;
        c.itemsPerTurn = n;
        h.setup(n * 3, c);
        h.step(int32_t(n));
        h.activate();
        h.update(trig);
        REQUIRE(h.cursorAngle().raw() == 2048);
        h.step(int32_t(n));
        h.activate();
        h.update(trig);
        REQUIRE(h.cursorAngle().raw() == 4096);
    }
}

// --- the selected item keeps a slot when the spans do not fit ---

TEST_CASE("HelixSelector keeps the selected item when spans exceed the slot cap") {
    HelixSelector h;
    HelixSelector::Config c;
    c.itemsPerTurn = 20;
    c.nearSpan = 13;
    c.farSpan = 48;
    h.setup(80, c);
    h.update(trig);
    REQUIRE(h.visibleCount() <= HelixSelector::c_maxSlots);
    bool found = false;
    for (unsigned i = 0; i < h.visibleCount(); i++) {
        if (h.slot(i).index == h.currentIndex()) found = true;
    }
    REQUIRE(found);
}

TEST_CASE("HelixSelector keeps the selected item when the near span alone does not fit") {
    HelixSelector h;
    HelixSelector::Config c;
    c.nearSpan = 48;
    c.farSpan = 13;
    h.setup(80, c);
    h.update(trig);
    // 14 in front of the cursor and before the camera, the cursor's, 13 behind.
    REQUIRE(h.visibleCount() == 28);
    bool found = false;
    for (unsigned i = 0; i < h.visibleCount(); i++) {
        if (h.slot(i).index == h.currentIndex()) found = true;
    }
    REQUIRE(found);
}

TEST_CASE("HelixSelector picks the same item halfway between two after a lap") {
    HelixSelector h;
    HelixSelector::Config c;
    c.itemsPerTurn = 8;
    unsigned activated = 99;
    h.setup(24, c);
    h.setOnEvent([&](HelixSelector::Event e) {
        if (e.type == HelixSelector::Event::Activated) activated = e.index;
    });
    h.setStickAngle(Angle(-128, Angle::RAW));
    h.activate();
    unsigned before = activated;
    h.update(trig);
    h.activate();
    REQUIRE(activated == before);
}

TEST_CASE("HelixSelector settles all the way to a target halfway between two items") {
    HelixSelector h;
    HelixSelector::Config c;
    unsigned activated = 99;
    h.setup(40, c);
    h.setOnEvent([&](HelixSelector::Event e) {
        if (e.type == HelixSelector::Event::Activated) activated = e.index;
    });
    // 2.5 items on a dial of 20.
    h.setStickAngle(Angle(0.25));
    for (int i = 0; i < 200; i++) h.update(trig);
    REQUIRE(h.currentIndex() == 3);
    REQUIRE(h.cursorAngle().raw() == Angle(0.25).raw());
    h.activate();
    REQUIRE(activated == 3);
}

TEST_CASE("HelixSelector lists the furthest slot first, whichever way the helix winds") {
    for (FixedPoint<> pitch : {FixedPoint<>(10.0), FixedPoint<>(-10.0)}) {
        HelixSelector h;
        HelixSelector::Config c;
        c.pitch = pitch;
        c.nearSpan = 3;
        c.farSpan = 7;
        h.setup(40, c);
        h.step(20);
        for (int i = 0; i < 200; i++) h.update(trig);
        REQUIRE(h.visibleCount() == 11);
        for (unsigned i = 1; i < h.visibleCount(); i++) REQUIRE(h.slot(i - 1).scale < h.slot(i).scale);
        // Seven away from the camera and three toward it, faded at the far end.
        REQUIRE(h.slot(0).index == (pitch.raw() > 0 ? 27u : 13u));
        REQUIRE(h.slot(10).index == (pitch.raw() > 0 ? 17u : 23u));
        REQUIRE(h.slot(0).fade.raw() == 0);
        REQUIRE(h.slot(10).fade.raw() == FixedPoint<>(1.0).raw());
    }
}
