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

#include "shello/cdplayer.hh"

namespace shello {

static constexpr int FRAMES_PER_SECOND = 75;
// The first two seconds of a disc cannot be played.
static constexpr int FIRST_FRAME = 2 * FRAMES_PER_SECOND;
// How many times to ask where the drive is before believing it: 5 seconds.
static constexpr int PATIENCE = 75;

void CDPlayer::open(psyqo::CDRomDevice &device) {
    m_device = &device;
    m_state = State::Closed;
    m_waiting = true;
    m_locating = m_stopping = m_moved = false;
    m_wanted = true;
    m_tracks = 0;
    m_track = 1;
    m_seconds = 0;
    m_from = 0;
    m_device->getTOCSize(&m_tracks, [this](bool success) {
        m_waiting = false;
        m_state = success && (m_tracks > 0) ? State::Stopped : State::Failed;
    });
}

void CDPlayer::begin() {
    m_waiting = true;
    m_moved = m_settled = false;
    m_patience = PATIENCE;
    m_startTrack = m_from == 0 ? m_track : 0;
    m_startFrame = m_from;
    // Called when the music starts, and once more when it ends.
    auto callback = [this](bool success) {
        m_waiting = false;
        if (success && (m_state != State::Playing)) {
            m_state = State::Playing;
            return;
        }
        // The end of the disc, or an error. That is what a jump past the end gives,
        // and also the lid, which checkLid() finds out about.
        m_state = State::Stopped;
        if (!success || !m_stopping) {
            m_wanted = false;
            go(1);
        }
        m_stopping = false;
    };
    if (m_from != 0) {
        m_device->playCDDADisc(psyqo::MSF(m_from), callback);
    } else {
        m_device->playCDDADisc(unsigned(m_track), callback);
    }
}

void CDPlayer::update() {
    if (m_waiting || m_locating) return;
    if (m_state == State::Stopped) {
        if (m_wanted) {
            begin();
        } else if ((++m_updates % 16) == 0) {
            checkLid();
        }
        return;
    }
    if (m_state != State::Playing) return;
    // Asked to pause while it is still on its way, the drive answers with an error,
    // and plays on.
    if (m_settled && (!m_wanted || m_moved)) {
        m_waiting = m_stopping = true;
        m_device->pauseCDDA();
        return;
    }
    if ((++m_updates % 4) != 0) return;
    m_locating = true;
    m_device->getPlaybackLocation(&m_location, [this](psyqo::CDRomDevice::PlaybackLocation *location) {
        m_locating = false;
        if (location) located(*location);
    });
}

void CDPlayer::located(const psyqo::CDRomDevice::PlaybackLocation &location) {
    if (!m_settled) {
        // It can take seconds to get there. Until then this is some place on the way,
        // and right after that it can still be the end of the track before.
        const int ahead = int(location.absolute.toLBA()) - int(m_startFrame);
        const bool there = m_startTrack != 0 ? int(location.track) == m_startTrack
                                             : (ahead > -FRAMES_PER_SECOND) && (ahead < 10 * FRAMES_PER_SECOND);
        if (!there && (--m_patience > 0)) return;
        m_settled = true;
    }
    if (m_moved || (location.track == 0) || (location.track > m_tracks)) return;
    m_track = location.track;
    // The time counts down in the pause before a track.
    m_seconds = location.index == 0 ? 0 : location.relative.m * 60 + location.relative.s;
    m_from = location.absolute.toLBA();
}

// The drive says nothing on its own about the lid while it is not playing.
void CDPlayer::checkLid() {
    m_waiting = true;
    m_device->getStatus(&m_status, [this](bool success) {
        m_waiting = false;
        if (success && (m_status & 0x10)) m_state = State::Failed;
    });
}

void CDPlayer::go(int track) {
    if ((track < 1) || (track > int(m_tracks))) return;
    m_track = track;
    m_seconds = 0;
    m_from = 0;
    m_moved = true;
}

void CDPlayer::previous() { go((m_seconds > 2) || (m_track == 1) ? m_track : m_track - 1); }

void CDPlayer::next() { go(m_track + 1); }

void CDPlayer::skip(int seconds) {
    if (!m_wanted || m_moved || (m_from == 0)) return;
    if (seconds < -m_seconds) seconds = -m_seconds;
    const int to = int(m_from) + seconds * FRAMES_PER_SECOND;
    m_from = to < FIRST_FRAME ? FIRST_FRAME : to;
    m_seconds += seconds;
    m_moved = true;
}

}  // namespace shello
