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
#include "psyqo/coroutine.hh"
#include "psyqo/iso9660-parser.hh"

namespace psyqo {
class GPU;
}

namespace shello {

// Looks at the disc and publishes an observable state for the scene to react to.
//
// A failed look names its reason. After a few tries in a row that all failed, the
// drive is left alone until the lid is opened and closed, except that a disc it could
// not read gets another try now and then. In the emulator the disc can also change
// without the lid moving, so there it keeps looking.
class CDChecker {
  public:
    enum class State {
        Checking,  // looking at the disc, no verdict yet
        Error,     // nothing bootable, failure() says why
        Success,   // a bootable data disc was found
    };

    enum class Failure : uint8_t {
        None,
        Drive,           // the drive does not answer
        LidOpen,         // the lid is open
        NoDisc,          // the drive is empty
        Audio,           // a music disc
        Unlicensed,      // a data disc this console refuses to read
        Unreadable,      // a disc the drive recognizes but cannot read
        NotAGame,        // readable, without SYSTEM.CNF or PSX.EXE
        NoBootLine,      // SYSTEM.CNF does not say what to start
        MissingProgram,  // SYSTEM.CNF names a program which is not there, see bootPath()
    };

    // Must be called from the Application's prepare() (after gpu().initialize()).
    void prepare(psyqo::GPU &gpu);
    // Kicks off the probe coroutine; call once from createScene().
    void start();

    // Once there is a verdict of Success: makes sure that the lid stayed closed
    // since. isConfirmed() says so soon after, or else the check starts again.
    void confirm() {
        m_coroutine = recheck();
        m_coroutine.resume();
    }
    bool isConfirmed() const { return m_confirmed; }

    // Lends the drive to somebody else, who has to wait until lent() says so.
    void borrow() { m_borrowed = true; }
    // The drive reports a closed lid only once, so a borrower that saw it has to say so.
    void giveBack(bool lidOpened) {
        if (lidOpened) fail(Failure::LidOpen);
        m_borrowed = m_lent = false;
    }
    bool lent() const { return m_lent; }
    psyqo::CDRomDevice &device() { return m_cdrom; }

    State state() const { return m_state; }
    bool isError() const { return m_state == State::Error; }
    bool isSuccess() const { return m_state == State::Success; }
    Failure failure() const { return m_failure; }
    const char *bootPath() const { return m_bootPath; }

  private:
    psyqo::Coroutine<> probe();
    psyqo::Coroutine<> recheck();
    psyqo::Coroutine<> waitForLid();
    psyqo::Coroutine<bool> isLidOpen();
    psyqo::Coroutine<Failure> examine();
    psyqo::Coroutine<Failure> examineFiles();
    psyqo::Coroutine<bool> unlock(const char *region);
    void allow(uint32_t time);
    void fail(Failure failure) {
        m_failure = failure;
        m_state = State::Error;
    }

    psyqo::GPU *m_gpu = nullptr;
    psyqo::CDRomDevice m_cdrom;
    psyqo::ISO9660Parser m_isoParser = psyqo::ISO9660Parser(&m_cdrom);
    psyqo::Coroutine<> m_coroutine;
    uintptr_t m_timer = 0;
    bool m_silent = false;  // the drive let a time limit pass, and was not reset since
    bool m_borrowed = false;
    bool m_lent = false;
    bool m_confirmed = false;
    unsigned m_rechecks = 0;
    State m_state = State::Checking;
    Failure m_failure = Failure::None;
    char m_bootPath[64] = {};
    alignas(4) uint8_t m_sector[2048];
};

}  // namespace shello
