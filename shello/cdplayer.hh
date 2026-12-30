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

#include "psyqo/cdrom-device.hh"

namespace shello {

// Plays a music disc: which track, from where, and going on to the next one until
// the end of the disc. Call update() often; everything else says what to do next.
class CDPlayer {
  public:
    // The drive has to be idle, and stay out of anybody else's hands until idle()
    // says so after a close().
    void open(psyqo::CDRomDevice &device);
    void close() { m_wanted = false; }
    bool idle() const { return !m_waiting && !m_locating && (m_state != State::Playing); }
    void update();

    bool playing() const { return m_wanted; }
    // The lid was opened.
    bool failed() const { return m_state == State::Failed; }
    int tracks() const { return m_tracks; }
    int track() const { return m_track; }
    // Seconds into the track.
    int seconds() const { return m_seconds; }

    void toggle() { m_wanted = !m_wanted; }
    void go(int track);
    void previous();
    void next();
    void skip(int seconds);

  private:
    enum class State : uint8_t { Closed, Stopped, Playing, Failed };
    void begin();
    void checkLid();
    void located(const psyqo::CDRomDevice::PlaybackLocation &location);

    psyqo::CDRomDevice *m_device = nullptr;
    psyqo::CDRomDevice::PlaybackLocation m_location;
    State m_state = State::Closed;
    // For the drive to start or stop, and for it to say where it is.
    bool m_waiting = false;
    bool m_locating = false;
    // It was asked to stop, so stopping is not the end of the disc.
    bool m_stopping = false;
    bool m_wanted = false;
    // Playing is to go on from somewhere else.
    bool m_moved = false;
    unsigned m_updates = 0;
    unsigned m_tracks = 0;
    int m_track = 1;
    int m_seconds = 0;
    // Whether the drive got to where it was sent, and where that is.
    bool m_settled = false;
    int m_patience = 0;
    int m_startTrack = 0;
    uint32_t m_startFrame = 0;
    uint8_t m_status = 0;
    // Where to start: the start of m_track, or this frame of the disc if not 0.
    uint32_t m_from = 0;
};

}  // namespace shello
