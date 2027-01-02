/*

MIT License

Copyright (c) 2022 PCSX-Redux authors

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

#include <EASTL/fixed_string.h>
#include <EASTL/string_view.h>
#include <stdint.h>

#include <coroutine>

#include "common/hardware/pcsxhw.h"
#include "common/kernel/pcdrv.h"
#include "common/syscalls/syscalls.h"
#include "psyqo/application.hh"
#include "psyqo/cdrom-device.hh"
#include "psyqo/coroutine.hh"
#include "psyqo/gpu.hh"
#include "psyqo/hardware/sbus.hh"
#include "psyqo/iso9660-parser.hh"
#include "psyqo/kernel.hh"
#include "psyqo/msf.hh"
#include "psyqo/scene.hh"
#include "psyqo/strings-helpers.hh"
#include "tests/psyqo/lib/aborts.hh"

// Checks the CD-ROM device and the ISO9660 parser against the disc built by
// make-disc.lua: a Mode 2 data track with a zero-byte file, a multi-sector
// file, a long-named file and a three-sector directory, plus twelve audio
// tracks so the table of contents passes ten tracks. Then the device under
// what a program does to it while it is busy: playback commands on top of each
// other, coroutines destroyed in the middle of a read, a timer that starts a
// playback during a blocking read.

namespace {

// Track count of the disc make-disc.lua writes: one data track and twelve
// audio tracks. More than ten exercises the BCD track-number decoding.
constexpr unsigned kTracks = 13;

// First bytes make-disc.lua stamps into the two files read back below.
constexpr uint8_t kBigMark = 0xb1;
constexpr uint8_t kLongMark = 0x77;

// make-disc.lua fills DATA with F00.BIN to F79.BIN, each starting with its number.
constexpr unsigned kDataFiles = 80;
constexpr char kLastFile[] = "F79.BIN;1";

using DirEntry = psyqo::ISO9660Parser::DirEntry;

class CDRomTest final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::CDRomDevice m_cdrom;
    psyqo::ISO9660Parser m_parser = psyqo::ISO9660Parser(&m_cdrom);
    psyqo::Coroutine<> m_coroutine;
    unsigned m_failures = 0;

    psyqo::Coroutine<> runChecks();
    psyqo::Coroutine<> checkPlayback();
    psyqo::Coroutine<> checkDestroyed();
    psyqo::Coroutine<> checkBlocking();

    // Whether the drive is done after that many milliseconds at most.
    psyqo::Coroutine<bool> settles(unsigned ms);
};

class TestScene final : public psyqo::Scene {
    void frame() override;
};

CDRomTest app;
TestScene scene;

alignas(4) uint8_t s_buffer[2048 * 16 + 4];
uint8_t s_bufferA[2048];
uint8_t s_bufferB[2048];
psyqo::MSF s_toc[100];
psyqo::MSF s_tocSnapshot[100];

// psyqo's startup clears the BIOS exception handler queues and installs its
// own, which unhooks a resident debugger. The queue heads are saved before
// main, so before psyqo runs, and put back at exit.
struct HandlerQueues {
    HandlerQueues() {
        m_table = *reinterpret_cast<volatile uint32_t *volatile *>(0x80000100);
        m_size = *reinterpret_cast<volatile uint32_t *>(0x80000104) / sizeof(uint32_t);
        if (m_size > 8) m_size = 8;
        for (unsigned i = 0; i < m_size; i++) m_saved[i] = m_table[i];
    }
    void restore() {
        for (unsigned i = 0; i < m_size; i++) m_table[i] = m_saved[i];
    }
    volatile uint32_t *m_table;
    unsigned m_size;
    uint32_t m_saved[8];
};
HandlerQueues s_handlerQueues;

// pcsx_exit ends the run on the emulator. On hardware it is a no-op, so
// follow it with PCexitBreak from common/kernel/pcdrv.h, which halts
// into the resident debugger with the code in $a0.
[[noreturn]] void finish(int code) {
    pcsx_exit(code);
    psyqo::Kernel::fastEnterCriticalSection();
    s_handlerQueues.restore();
    PCexitBreak(code);
    while (1);
}

void check(const char *name, bool pass) {
    if (!pass) app.m_failures++;
    ramsyscall_printf("%-42s %s\n", name, pass ? "PASS" : "FAIL");
}

// An awaiter that runs an already-populated TaskQueue and resumes the
// coroutine when the queue finishes, yielding whether it succeeded.
struct RunQueue {
    psyqo::TaskQueue &m_queue;
    bool m_ok = true;
    bool await_ready() const { return false; }
    template <typename U>
    void await_suspend(std::coroutine_handle<U> handle) {
        m_queue.butCatch([this](psyqo::TaskQueue *) { m_ok = false; });
        m_queue.finally([handle](psyqo::TaskQueue *) { handle.resume(); });
        m_queue.run();
    }
    bool await_resume() const { return m_ok; }
};

constexpr uint32_t kVolumeDescriptor = 16;
bool isVolumeDescriptor(const uint8_t *buffer) { return __builtin_memcmp(buffer, "\1CD001\1", 7) == 0; }

unsigned s_played = 0;   // calls of the playback's callback
unsigned s_located = 0;  // and of the location's
unsigned s_nowhere = 0;  // of these, with a null pointer
psyqo::CDRomDevice::PlaybackLocation s_location;

void played(bool success) {
    if (success) s_played++;
}
void located(psyqo::CDRomDevice::PlaybackLocation *location) {
    s_located++;
    if (location) {
        s_location = *location;
    } else {
        s_nowhere++;
    }
}

// Asks again and again, until nothing plays.
unsigned s_spin = 0;
void locatedAgain(psyqo::CDRomDevice::PlaybackLocation *location) {
    located(location);
    if (app.m_cdrom.isIdle()) return;
    for (unsigned i = 0; i < s_spin; i++) __asm__ volatile("");
    app.m_cdrom.getPlaybackLocation(locatedAgain);
}

unsigned s_resumed = 0;
psyqo::Coroutine<> awaitRead(uint32_t count) {
    co_await app.m_cdrom.readSectorsForCoroutine(kVolumeDescriptor, count, s_buffer);
    s_resumed++;
}
psyqo::Coroutine<> awaitReset() {
    co_await app.m_cdrom.reset();
    s_resumed++;
}
psyqo::Coroutine<> awaitTOCSize() {
    co_await app.m_cdrom.getTOCSize();
    s_resumed++;
}
psyqo::Coroutine<> awaitTOC() {
    co_await app.m_cdrom.readTOC(s_toc, 100);
    s_resumed++;
}
psyqo::Coroutine<> awaitMute() {
    co_await app.m_cdrom.mute();
    s_resumed++;
}
psyqo::Coroutine<> awaitUnmute() {
    co_await app.m_cdrom.unmute();
    s_resumed++;
}
uint8_t s_status;
psyqo::Coroutine<> awaitStatus() {
    co_await app.m_cdrom.getStatus(&s_status);
    s_resumed++;
}
psyqo::Coroutine<> awaitCommand() {
    psyqo::Hardware::CDRom::CDRomCommandBuffer none;
    co_await app.m_cdrom.command(0x13, none, &s_status);
    s_resumed++;
}
psyqo::CDRomDevice::DiscID s_id;
psyqo::Coroutine<> awaitDiscID() {
    co_await app.m_cdrom.getDiscID(&s_id);
    s_resumed++;
}
// Nothing plays, so this one gets its null pointer from the callback queue.
psyqo::Coroutine<> awaitLocation() {
    co_await app.m_cdrom.getPlaybackLocation();
    s_resumed++;
}

}  // namespace

psyqo::Coroutine<bool> CDRomTest::settles(unsigned ms) {
    using namespace psyqo::timer_literals;
    for (unsigned i = 0; (i < ms) && !m_cdrom.isIdle(); i++) co_await gpu().delay(1_ms);
    co_return m_cdrom.isIdle();
}

psyqo::Coroutine<> CDRomTest::checkPlayback() {
    using namespace psyqo::timer_literals;
    // A pause and a stop at different distances from the location request before
    // them: the drive has not looked at it, is working on it, or has answered.
    static const uint16_t c_spins[] = {0, 100, 400, 1600, 6400};
    for (unsigned stop = 0; stop < 2; stop++) {
        for (unsigned spin : c_spins) {
            s_played = s_located = s_nowhere = 0;
            m_cdrom.playCDDATrack(2, played);
            for (unsigned i = 0; (i < 2000) && (s_played == 0); i++) co_await gpu().delay(1_ms);
            co_await gpu().delay(100_ms);
            const bool playing = s_played == 1;
            m_cdrom.getPlaybackLocation(located);
            for (unsigned i = 0; i < spin; i++) __asm__ volatile("");
            if (stop) {
                m_cdrom.stopCDDA();
            } else {
                m_cdrom.pauseCDDA();
            }
            const bool idle = co_await settles(1500);
            // The table of contents has no frames, so the start is up to a second early.
            const unsigned at = s_location.absolute.toLBA(), start = s_toc[2].toLBA();
            const bool pass = playing && idle && (s_played == 2) && (s_located == 1) && (s_nowhere == 0) &&
                              (at >= start) && (at < start + 75);
            if (!pass) {
                ramsyscall_printf("spin %u: playing %d idle %d played %u located %u nowhere %u track %u at %u\n", spin,
                                  playing, idle, s_played, s_located, s_nowhere, s_location.track, at);
            }
            check(stop ? "location, then stop" : "location, then pause", pass);
            // Without its answers, the device is of no more use.
            if (!idle) finish(1);
        }
    }

    s_played = s_located = s_nowhere = 0;
    m_cdrom.playCDDATrack(2, played);
    for (unsigned i = 0; (i < 2000) && (s_played == 0); i++) co_await gpu().delay(1_ms);
    m_cdrom.pauseCDDA();
    m_cdrom.getPlaybackLocation(located);
    bool idle = co_await settles(1500);
    check("pause, then location", idle && (s_played == 2) && (s_located == 1) && (s_nowhere == 1));
    if (!idle) finish(1);

    s_located = s_nowhere = 0;
    unsigned read = 0;
    m_cdrom.readSectors(kVolumeDescriptor, 1, s_buffer, [&read](bool success) { read = success ? 1 : 2; });
    bool refused = aborts([]() { app.m_cdrom.getPlaybackLocation(located); });
    // The stop above can have left the motor off.
    idle = co_await settles(9000);
    check("location during a read",
          !refused && idle && (read == 1) && isVolumeDescriptor(s_buffer) && (s_located == 1) && (s_nowhere == 1));
    if (!idle) finish(1);

    // What the documentation says to do when the drive is needed in the middle of a song.
    s_played = s_located = s_nowhere = 0;
    m_cdrom.playCDDATrack(psyqo::MSF(0, 5, 50), played);  // in track 3
    for (unsigned i = 0; (i < 2000) && (s_played == 0); i++) co_await gpu().delay(1_ms);
    co_await gpu().delay(700_ms);
    m_cdrom.getPlaybackLocation(located);
    m_cdrom.pauseCDDA();
    idle = co_await settles(1500);
    const psyqo::MSF from = s_location.absolute;
    bool ok = idle && co_await m_cdrom.readSectorsForCoroutine(kVolumeDescriptor, 1, s_buffer);
    m_cdrom.playCDDATrack(from, played);
    for (unsigned i = 0; (i < 2000) && (s_played < 3); i++) co_await gpu().delay(1_ms);
    co_await gpu().delay(50_ms);
    m_cdrom.getPlaybackLocation(located);
    co_await settles(3000);
    const unsigned paused = from.toLBA(), later = s_location.absolute.toLBA();
    ramsyscall_printf("paused at %u, then at %u of track %u\n", paused, later, s_location.track);
    check("playback goes on after a read", ok && (s_played == 4) && (s_located == 2) && (s_nowhere == 0) &&
                                               (s_location.track == 3) && (later + 4 >= paused) &&
                                               (later < paused + 30));

    // The track ends with a request under way most of the time. A drive still answers that one,
    // after it told about the end, so the device is not idle before that.
    ok = true;
    unsigned answers = 0;
    for (unsigned i = 0; i < 6; i++) {
        s_played = s_located = s_nowhere = 0;
        s_spin = i * 500;
        m_cdrom.playCDDATrack(kTracks, played);
        for (unsigned j = 0; (j < 2000) && (s_played == 0); j++) co_await gpu().delay(1_ms);
        locatedAgain(nullptr);
        idle = co_await settles(5000);
        if (!idle) break;
        read = 0;
        m_cdrom.readSectors(kVolumeDescriptor, 1, s_buffer, [&read](bool success) { read = success ? 1 : 2; });
        idle = co_await settles(9000);
        ok = ok && idle && (s_played == 2) && (read == 1) && isVolumeDescriptor(s_buffer);
        answers += s_located - s_nowhere;
    }
    ramsyscall_printf("%u locations until the ends\n", answers);
    check("the end of a track during a request", ok && idle && (answers > 100));
    if (!idle) finish(1);
}

psyqo::Coroutine<> CDRomTest::checkDestroyed() {
    struct Case {
        const char *name;
        psyqo::Coroutine<> (*start)();
    };
    static const Case c_cases[] = {
        {"destroyed while it reads", []() { return awaitRead(16); }},
        {"destroyed while it reads nothing", []() { return awaitRead(0); }},
        {"destroyed while it resets", awaitReset},
        {"destroyed while it gets the TOC size", awaitTOCSize},
        {"destroyed while it reads the TOC", awaitTOC},
        {"destroyed while it mutes", awaitMute},
        {"destroyed while it unmutes", awaitUnmute},
        {"destroyed while it gets the status", awaitStatus},
        {"destroyed while it runs a command", awaitCommand},
        {"destroyed while it identifies the disc", awaitDiscID},
        {"destroyed while it asks for a location", awaitLocation},
    };
    using namespace psyqo::timer_literals;
    for (auto &c : c_cases) {
        s_resumed = 0;
        {
            auto coroutine = c.start();
            coroutine.resume();
            if (coroutine.done()) s_resumed = 100;
        }
        // One call at least of the callback queue.
        co_await gpu().delay(1_ms);
        const bool idle = co_await settles(5000);
        check(c.name, idle && (s_resumed == 0));
        // And one that is left alone goes on.
        s_resumed = 0;
        auto coroutine = c.start();
        coroutine.resume();
        co_await gpu().delay(1_ms);
        co_await settles(5000);
        if (s_resumed != 1) check("  left alone", false);
    }
}

psyqo::Coroutine<> CDRomTest::checkBlocking() {
    using namespace psyqo::timer_literals;
    // A timer that is due every time, so also right after the read is complete.
    s_played = 0;
    static bool s_started;
    s_started = false;
    uintptr_t timer = gpu().armPeriodicTimer(1, [this](uint32_t) {
        if (s_started || !m_cdrom.isIdle()) return;
        s_started = true;
        m_cdrom.playCDDATrack(2, played);
    });
    bool ok = m_cdrom.readSectorsBlocking(kVolumeDescriptor, 8, s_buffer, gpu());
    check("a blocking read waits for itself only", ok && (s_played == 0));
    for (unsigned i = 0; (i < 2000) && (s_played == 0); i++) co_await gpu().delay(1_ms);
    gpu().cancelTimer(timer);
    if (s_played == 1) m_cdrom.pauseCDDA();
    check("and the playback starts after it", co_await settles(1500) && (s_played == 2));

    unsigned read = 0;
    m_cdrom.readSectors(kVolumeDescriptor, 0, nullptr, [&read](bool success) { read = success ? 1 : 2; });
    const bool busy = !m_cdrom.isIdle();
    check("busy until a read of nothing called back", busy && co_await settles(100) && (read == 1));

    // The DMA only takes the address of a word.
    read = 0;
    const bool refused = aborts([]() { app.m_cdrom.readSectors(kVolumeDescriptor, 1, s_buffer + 1, [](bool) {}); });
    co_await settles(1500);
    check("a buffer that is not aligned is refused", refused);
    const bool refusedBlocking =
        aborts([]() { app.m_cdrom.readSectorsBlocking(kVolumeDescriptor, 1, s_buffer + 2, app.gpu()); });
    check("and by the blocking read", refusedBlocking);
}

psyqo::Coroutine<> CDRomTest::runChecks() {
    using namespace psyqo::timer_literals;

    bool ready = false;
    for (int i = 0; i < 10 && !ready; i++) {
        ready = co_await m_cdrom.reset();
        if (!ready) co_await gpu().delay(200_ms);
    }
    check("reset the drive", ready);

    bool initialized = false;
    for (int i = 0; i < 10 && ready && !initialized; i++) {
        initialized = co_await m_parser.initialize();
        if (!initialized) co_await gpu().delay(200_ms);
    }
    check("initialize the ISO9660 parser", initialized);

    if (ready && initialized) {
        DirEntry root, bigFile, longFile, zeroFile, dataDir, dataLastFile;
        bool haveBig = false, haveLong = false, haveZero = false, haveData = false;
        unsigned longNameLen = 0, longFieldLen = 0;
        eastl::fixed_string<char, 64> longName;

        co_await m_parser.getDirentry("", &root);

        // Walking the root parses every record, including the long-named one;
        // the name field is a fixed, non-overflowing string, so that parse
        // must truncate rather than overrun.
        bool walked = co_await m_parser.walkDirectory(root, [&](eastl::string_view name, const DirEntry &entry) {
            if (psyqo::startsWith(name, "BIG")) {
                bigFile = entry;
                haveBig = true;
            } else if (psyqo::startsWith(name, "ZERO")) {
                zeroFile = entry;
                haveZero = true;
            } else if (psyqo::startsWith(name, "DATA") && entry.type == DirEntry::DIRECTORY) {
                dataDir = entry;
                haveData = true;
            } else if (psyqo::startsWith(name, "LONG")) {
                longFile = entry;
                haveLong = true;
                longNameLen = name.size();
                longFieldLen = entry.name.size();
                longName.assign(name.data(), name.size());
            }
            return false;
        });
        check("walk a directory without overflow", walked);
        check("find the disc's files and directory", haveBig && haveZero && haveData && haveLong);

        // A name longer than the field is truncated in the copied DirEntry,
        // while the on-disc name the walk reported stays whole.
        check("long name truncated to the field", longNameLen > 14 && longFieldLen == 14);

        // The lookup compares the whole on-disc name, so the long file is
        // still found by its full name.
        DirEntry lookedUp;
        bool foundLong = co_await m_parser.getDirentry(longName, &lookedUp);
        check("long name still found by lookup",
              foundLong && lookedUp.type == DirEntry::FILE && lookedUp.LBA == longFile.LBA);

        // The 80 files of DATA take three directory sectors, so the walk and
        // the lookup of the last file both have to read past the first.
        unsigned dataFiles = 0;
        bool walkedData = co_await m_parser.walkDirectory(dataDir, [&](eastl::string_view name, const DirEntry &entry) {
            if (entry.type == DirEntry::FILE) dataFiles++;
            if (name == kLastFile) dataLastFile = entry;
            return false;
        });
        check("walk reports every file", walkedData && dataFiles == kDataFiles);
        eastl::fixed_string<char, 96> deepPath = "DATA/";
        deepPath.append(kLastFile);
        DirEntry deep;
        bool foundDeep = co_await m_parser.getDirentry(deepPath, &deep);
        s_buffer[0] = 0;
        bool readDeep = foundDeep && co_await m_cdrom.readSectorsForCoroutine(deep.LBA, 1, s_buffer);
        check("lookup across a multi-sector directory",
              readDeep && deep.LBA == dataLastFile.LBA && s_buffer[0] == kDataFiles - 1);

        // Two scheduled reads in one queue each read their own sector, rather
        // than both reading the last one scheduled.
        if (haveBig && haveLong) {
            s_bufferA[0] = 0;
            s_bufferB[0] = 0;
            psyqo::TaskQueue queue;
            queue.startWith(m_cdrom.scheduleReadSectors(bigFile.LBA, 1, s_bufferA))
                .then(m_cdrom.scheduleReadSectors(longFile.LBA, 1, s_bufferB));
            bool ok = co_await RunQueue{queue};
            check("two scheduled reads keep their own sectors",
                  ok && s_bufferA[0] == kBigMark && s_bufferB[0] == kLongMark);
        }

        // The table of contents of a disc with more than ten tracks: the
        // track numbers come back in BCD and must decode.
        unsigned trackCount = co_await m_cdrom.getTOCSize();
        check("table of contents size decodes", trackCount == kTracks);

        for (auto &m : s_toc) m = {};
        bool readToc = co_await m_cdrom.readTOC(s_toc, 100);
        check("read a table of contents past ten tracks", readToc && (s_toc[kTracks].m || s_toc[kTracks].s));

        // Its size is the one of the buffer, also when there is no track it has room for.
        for (unsigned size = 0; size < 4; size++) {
            for (auto &m : s_toc) m = {0xff, 0xff, 0xff};
            bool ok = co_await m_cdrom.readTOC(s_toc, size);
            for (unsigned t = 0; t < 100; t++) {
                const bool read = s_toc[t].m != 0xff;
                if (read != ((t > 0) && (t < size))) ok = false;
            }
            check("a short table of contents stays in its buffer", ok);
        }

        // A scheduled table-of-contents read can be run more than once and
        // read the same thing every time.
        {
            psyqo::TaskQueue queue;
            queue.startWith(m_cdrom.scheduleReadTOC(s_toc, 100));
            for (auto &m : s_toc) m = {};
            bool ok1 = co_await RunQueue{queue};
            for (unsigned t = 0; t < 100; t++) s_tocSnapshot[t] = s_toc[t];
            bool run1Last = s_tocSnapshot[kTracks].m || s_tocSnapshot[kTracks].s;
            for (auto &m : s_toc) m = {};
            bool ok2 = co_await RunQueue{queue};
            bool run2Last = s_toc[kTracks].m || s_toc[kTracks].s;
            bool same = true;
            for (unsigned t = 0; t < 100; t++) {
                if (s_toc[t].m != s_tocSnapshot[t].m || s_toc[t].s != s_tocSnapshot[t].s ||
                    s_toc[t].f != s_tocSnapshot[t].f) {
                    same = false;
                    break;
                }
            }
            check("scheduled TOC read repeats correctly", ok1 && ok2 && run1Last && run2Last && same);
        }

        // Every sector's DMA runs with another COM_DELAY, which breaks 32-bit
        // writes to the SPU if it stays.
        check("COM_DELAY is the BIOS's again after reading", uint32_t(psyqo::Hardware::SBus::ComCtrl) == 0x132c);

        co_await checkPlayback();
        co_await checkDestroyed();
        co_await checkBlocking();

        // A zero-byte file asks for zero sectors; the read has to complete.
        // This is left last because the unfixed drive never finishes it.
        check("zero-byte file has size zero", haveZero && zeroFile.size == 0);
        bool zeroRead = co_await m_cdrom.readSectorsForCoroutine(zeroFile.LBA, 0, s_buffer);
        check("zero-sector read completes", zeroRead);
    }

    if (m_failures == 0) {
        ramsyscall_printf("All CDRom checks passed\n");
    } else {
        ramsyscall_printf("%u CDRom check(s) FAILED\n", m_failures);
    }
    finish(m_failures == 0 ? 0 : 1);
    co_return;
}

void CDRomTest::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
    m_cdrom.prepare();
}

void CDRomTest::createScene() {
    pushScene(&scene);
    m_coroutine = runChecks();
    m_coroutine.resume();
}

void TestScene::frame() { app.gpu().clear({{.r = 0, .g = 34, .b = 68}}); }

int main() { return app.run(); }
