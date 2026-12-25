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

#include "shello/cdcheck.hh"

#include "common/hardware/pcsxhw.h"
#include "psyqo/gpu.hh"
#include "shello/bootline.hh"

namespace shello {

using namespace psyqo::timer_literals;

void CDChecker::prepare(psyqo::GPU &gpu) {
    m_gpu = &gpu;
    m_cdrom.prepare();
}

void CDChecker::start() {
    m_coroutine = probe();
    m_coroutine.resume();
}

psyqo::Coroutine<> CDChecker::probe() {
    while (true) {
        // The first verdict goes up right away, and stays up while the drive gets
        // two more chances: one that is still spinning up may not see its disc yet.
        for (unsigned i = 0; i < 3; i++) {
            if (i != 0) co_await m_gpu->delay(1_s);
            auto failure = co_await examine();
            if (failure == Failure::None) {
                m_failure = failure;
                m_state = State::Success;
                co_return;
            }
            fail(failure);
            if ((failure == Failure::LidOpen) || (failure == Failure::Audio)) break;
        }
        // A drive that does not answer cannot tell about its lid either.
        if (m_failure == Failure::Drive) {
            co_await m_gpu->delay(1_s);
        } else {
            co_await waitForLid();
        }
    }
}

psyqo::Coroutine<> CDChecker::recheck() {
    // The drive says that the lid is open until it is asked with the lid closed,
    // so the first answer covers all the time since the verdict. A lid opening
    // right now can answer in place of the status, with an error.
    uint8_t status = 0;
    m_confirmed = co_await m_cdrom.getStatus(&status) && ((status & 0x10) == 0);
    // A worn switch can say so again and again: after two more checks, a lid that
    // is closed now has to do.
    if (!m_confirmed && (m_rechecks >= 2)) m_confirmed = !co_await isLidOpen();
    m_rechecks++;
    if (m_confirmed) co_return;
    m_failure = Failure::None;
    m_state = State::Checking;
    co_await probe();
}

psyqo::Coroutine<> CDChecker::waitForLid() {
    const bool inEmulator = pcsx_present();
    unsigned polls = 0;
    while (true) {
        if (m_borrowed) {
            m_lent = true;
            while (m_lent) co_await m_gpu->delay(100_ms);
        }
        co_await m_gpu->delay(500_ms);
        uint8_t status = 0;
        if (!co_await m_cdrom.getStatus(&status)) continue;
        if (status & 0x10) {
            fail(Failure::LidOpen);
        } else if (m_failure == Failure::LidOpen) {
            // Just closed: this is a new disc, or the old one again.
            m_failure = Failure::None;
            m_state = State::Checking;
            co_return;
        } else if (inEmulator || ((m_failure == Failure::Unreadable) && (++polls == 20))) {
            // A worn drive can still get there. It gets another go every 10 seconds.
            co_return;
        }
    }
}

psyqo::Coroutine<bool> CDChecker::isLidOpen() {
    // The first status after the lid was closed, or after power-on, still says open.
    // A lid opening right now can answer in place of the status, with an error.
    uint8_t status = 0;
    for (unsigned i = 0; i < 3; i++) {
        // Lets a reply to the previous command arrive, when an error came before it.
        co_await m_gpu->delay(20_ms);
        if (co_await m_cdrom.getStatus(&status) && ((status & 0x10) == 0)) co_return false;
    }
    co_return (status & 0x10) != 0;
}

psyqo::Coroutine<CDChecker::Failure> CDChecker::examine() {
    using Kind = psyqo::CDRomDevice::DiscID::Kind;

    if (co_await isLidOpen()) co_return Failure::LidOpen;
    if (!co_await m_cdrom.reset()) {
        if (co_await isLidOpen()) co_return Failure::LidOpen;
        co_return Failure::Drive;
    }

    psyqo::CDRomDevice::DiscID id;
    for (unsigned i = 0; i < 20; i++) {
        co_await m_cdrom.getDiscID(&id);
        if (id.kind != Kind::NOT_READY) break;
        if (co_await isLidOpen()) co_return Failure::LidOpen;
        co_await m_gpu->delay(250_ms);
    }
    if (id.kind == Kind::NO_DISC) co_return Failure::NoDisc;
    if (id.kind == Kind::AUDIO) co_return Failure::Audio;

    auto failure = co_await examineFiles();
    if ((failure == Failure::Unreadable) && (id.kind == Kind::UNLICENSED)) {
        // A burned disc, or one from another region.
        for (auto region : {"of America", "(Europe)", "World wide"}) {
            if (!co_await unlock(region)) break;
            if (!co_await m_cdrom.readSectorsForCoroutine(16, 1, m_sector)) continue;
            // It reads now. What goes wrong from here on is not about the license.
            id.kind = Kind::LICENSED;
            failure = co_await examineFiles();
            break;
        }
    }
    if (failure != Failure::Unreadable) co_return eastl::move(failure);

    // Something could not be read. What the drive said about the disc tells why.
    uint8_t status = 0;
    co_await m_cdrom.getStatus(&status);
    if (status & 0x10) co_return Failure::LidOpen;
    if (id.kind == Kind::NOT_READY) co_return Failure::Unreadable;
    if (id.kind == Kind::UNLICENSED) co_return Failure::Unlicensed;
    if ((id.kind == Kind::LICENSED) && (id.type == 0)) co_return Failure::Audio;
    if ((status & 0x02) == 0) co_return Failure::NoDisc;
    co_return Failure::Unreadable;
}

// Makes the drive read discs without a license. It has to be told whose drive it
// is, in seven commands, and says that each of them is an error. It then stays that
// way until it is reset or turned off: not for the Init command games send. Drives
// of Japanese consoles do not know these commands. False if the lid was opened.
psyqo::Coroutine<bool> CDChecker::unlock(const char *region) {
    static constexpr uint8_t FIRST = 0x50;
    const char *const words[] = {"", "Licensed by", "Sony", "Computer", "Entertainment", region, ""};
    for (unsigned i = 0; i < 7; i++) {
        psyqo::Hardware::CDRom::CDRomCommandBuffer arguments;
        while (words[i][arguments.size]) {
            arguments.buffer[arguments.size] = words[i][arguments.size];
            arguments.size++;
        }
        uint8_t status;
        co_await m_cdrom.command(FIRST + i, arguments, &status);
        if (status & 0x10) co_return false;
    }
    co_return true;
}

psyqo::Coroutine<CDChecker::Failure> CDChecker::examineFiles() {
    using DirEntry = psyqo::ISO9660Parser::DirEntry;

    if (!co_await m_isoParser.initialize()) {
        // Either the sector cannot be read, or it holds something else.
        if (co_await m_cdrom.readSectorsForCoroutine(16, 1, m_sector)) co_return Failure::NotAGame;
        co_return Failure::Unreadable;
    }

    DirEntry entry;
    if (!co_await m_isoParser.getDirentry("SYSTEM.CNF;1", &entry)) co_return Failure::Unreadable;
    // The BIOS falls back to PSX.EXE without a SYSTEM.CNF, but not with an empty one.
    if (entry.type != DirEntry::FILE) {
        if (!co_await m_isoParser.getDirentry("PSX.EXE;1", &entry)) co_return Failure::Unreadable;
        co_return (entry.type == DirEntry::FILE) ? Failure::None : Failure::NotAGame;
    }

    if (entry.size == 0) co_return Failure::NoBootLine;

    const uint32_t size = entry.size < sizeof(m_sector) ? entry.size : sizeof(m_sector);
    if (!co_await m_cdrom.readSectorsForCoroutine(entry.LBA, 1, m_sector)) co_return Failure::Unreadable;
    auto line = parseBootLine(reinterpret_cast<const char *>(m_sector), size, m_bootPath, sizeof(m_bootPath));
    if (line == BootLine::MISSING) co_return Failure::NoBootLine;
    if (line == BootLine::UNKNOWN) co_return Failure::None;

    if (!co_await m_isoParser.getDirentry(m_bootPath, &entry)) co_return Failure::Unreadable;
    co_return (entry.type == DirEntry::FILE) ? Failure::None : Failure::MissingProgram;
}

}  // namespace shello
