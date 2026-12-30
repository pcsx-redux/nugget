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

// Checks the CD-ROM device and the ISO9660 parser against the disc built by
// make-disc.lua: a Mode 2 data track with a zero-byte file, a multi-sector
// file, a long-named file and a three-sector directory, plus twelve audio
// tracks so the table of contents passes ten tracks.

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
};

class TestScene final : public psyqo::Scene {
    void frame() override;
};

CDRomTest app;
TestScene scene;

uint8_t s_buffer[2048];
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

}  // namespace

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
