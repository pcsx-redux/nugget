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

#include "psyqo/monitor.hh"

#include <stddef.h>
#include <stdint.h>

#include "common/hardware/dma.h"
#include "common/util/encoder.hh"
#include "monitor/cop0dbg.h"
#include "monitor/monitor.h"
#include "psyqo/application.hh"
#include "psyqo/gpu.hh"
#include "psyqo/hardware/gpu.hh"
#include "psyqo/host-link.hh"
#include "psyqo/kernel.hh"
#include "psyqo/src/monitor-transport.hh"

namespace {

using namespace psyqo::Monitor;

constexpr uint32_t c_stopBreak = 0x30b;

uint16_t s_caps = 0;
// The host asked for a stop while the program was stopped for something else.
// Its frame is gone from the link: the next frame callback acts on this.
bool s_stopPending = false;
// The commands registerVRAMCapture adds.
int (*s_vramCommand)(uint16_t type, const uint16_t* args, unsigned count) = nullptr;
const psyqo::GPU* s_gpu = nullptr;

// The registers vector.s saves, as words from 0x100, in the order of the REGS
// table: r0 to r31, SR, LO, HI. It reloads those with c_reloaded.
constexpr uint8_t c_reloaded = 0x80;
constexpr uint8_t c_notSaved = 0x7f;
constexpr uint8_t R(unsigned address) { return ((address - 0x100) / 4) | c_reloaded; }
constexpr uint8_t S(unsigned address) { return (address - 0x100) / 4; }
constexpr uint8_t c_slots[] = {
    c_notSaved, R(0x100), R(0x104), R(0x108), R(0x10c), R(0x110),   R(0x114), R(0x118), R(0x11c),
    R(0x120),   R(0x124), R(0x128), R(0x12c), R(0x130), R(0x134),   R(0x138), S(0x154), S(0x158),
    S(0x15c),   S(0x160), S(0x164), S(0x168), S(0x16c), S(0x170),   R(0x140), R(0x144), c_notSaved,
    c_notSaved, S(0x150), R(0x148), S(0x174), R(0x14c), c_notSaved, R(0x17c), R(0x178),
};
constexpr unsigned c_sp = 29, c_sr = 32, c_badVaddr = 35, c_cause = 36, c_pc = 37, c_regs = 38;

// In KSEG0: the compiler takes accesses to page 0 for null pointers.
uint32_t& savedRegister(unsigned slot) { return reinterpret_cast<uint32_t*>(0x80000100)[slot & 0x7f]; }

void sendWord32(uint32_t v) {
    Wire::transportSendWord(v & 0xffff);
    Wire::transportSendWord(v >> 16);
}

void sendStatus(uint16_t code) { Wire::transportSendFrame(code ? MON_ERROR : MON_ACK, &code, code != 0); }

struct Range {
    uint32_t start, end;
};

// Where a load gets an answer, in physical addresses. The RAM comes on top.
// The I/O area has gaps that raise bus errors, see tests/cpu/io-map.
constexpr Range c_ranges[] = {
    {0x1fc00000, 0x1fc80000}, {0x1f800000, 0x1f800400}, {0x1f801000, 0x1f801024}, {0x1f801040, 0x1f801064},
    {0x1f801070, 0x1f801078}, {0x1f801080, 0x1f801140}, {0x1f801800, 0x1f801804}, {0x1f801810, 0x1f801818},
    {0x1f801820, 0x1f801828}, {0x1f801c00, 0x1f802000},
};

// An access that faults here loses the registers of the program.
bool isMemory(uint32_t address, uint32_t size, bool write) {
    if (size == 0) return true;
    const uint32_t segment = address >> 29;
    if ((segment != 0) && (segment != 4) && (segment != 5)) return false;
    address &= 0x1fffffff;
    auto inside = [address, size](uint32_t start, uint32_t end) {
        return (address >= start) && (address < end) && (size <= (end - address));
    };
    // DRAM_CTRL: bits 9 and 11 give the size of the first bank, 8 and 11 that
    // of the second one, which bit 10 enables.
    const uint32_t ctrl = *reinterpret_cast<volatile uint32_t*>(0xbf801060);
    const unsigned low = (ctrl >> 11) & 1;
    uint32_t ram = 0x100000 << (((ctrl >> 8) & 2) | low);
    if (ctrl & 0x400) ram += 0x100000 << (((ctrl >> 7) & 2) | low);
    if (inside(0, ram)) return true;
    for (const auto& range : c_ranges) {
        if (!inside(range.start, range.end)) continue;
        if (range.start == 0x1fc00000) return !write;
        // The scratchpad is not in KSEG1.
        return (range.start != 0x1f800000) || (segment != 5);
    }
    return false;
}

constexpr uint32_t c_chunk = 8192;
constexpr unsigned c_commandWords = 16;
// What a command returns when it has sent its answer itself.
constexpr int c_answered = -1;

int readMemory(uint32_t address, uint32_t size) {
    if (!isMemory(address, size, false)) return MON_EBADADDR;
    do {
        const uint32_t chunk = size > c_chunk ? c_chunk : size;
        Wire::transportSendBegin(MON_DATA, 2 + (chunk + 1) / 2);
        sendWord32(chunk);
        Wire::transportSendBytes(reinterpret_cast<const uint8_t*>(address), chunk);
        Wire::transportSendEnd();
        address += chunk;
        size -= chunk;
    } while (size);
    return c_answered;
}

uint32_t receiveWord32() {
    const uint32_t low = Wire::transportRecvWord();
    return low | (uint32_t(Wire::transportRecvWord()) << 16);
}

// The bytes go to their place as they arrive, so an answer of ECKSUM comes too
// late for them. For a bad address nothing is stored.
int writeMemory(unsigned words) {
    if (words < 4) {
        while (words--) Wire::transportRecvWord();
        Wire::transportRecvEnd();
        return MON_EBADLEN;
    }
    const uint32_t address = receiveWord32();
    uint32_t size = receiveWord32();
    words -= 4;
    if (size > words * 2) size = words * 2;
    const bool good = isMemory(address, size, true);
    Wire::transportRecvBytes(reinterpret_cast<uint8_t*>(address), good ? size : 0, words);
    if (Wire::transportRecvEnd() != TRANSPORT_OK) return MON_ECKSUM;
    return good ? 0 : MON_EBADADDR;
}

struct Stop {
    uint16_t reason;
    uint32_t a;
    uint32_t b;
    uint32_t pc;
    bool canResume;
};

uint32_t getRegister(const Stop& stop, unsigned index) {
    if (index == c_sr) return psyqo::Kernel::Internal::getCop0Status();
    if (index == c_badVaddr) return stop.b;
    if (index == c_cause) return readCause();
    if (index == c_pc) return stop.pc;
    const uint8_t slot = c_slots[index];
    return slot == c_notSaved ? 0 : savedRegister(slot);
}

int setRegister(Stop& stop, unsigned index, uint32_t value) {
    if (index >= c_regs) return MON_EBADREG;
    if (!stop.canResume) return MON_EBADSTATE;
    if (index == 0) return 0;
    if (index == c_pc) {
        stop.pc = value;
        return 0;
    }
    if ((index >= sizeof(c_slots)) || ((c_slots[index] & c_reloaded) == 0)) return MON_EBADREG;
    savedRegister(c_slots[index]) = value;
    return 0;
}

int runCommand(Stop& stop, uint16_t type, const uint16_t* args, unsigned count) {
    auto word32 = [args](unsigned i) { return args[i] | (uint32_t(args[i + 1]) << 16); };
    switch (type) {
        case MON_PING:
            Wire::transportSendBegin(MON_PONG, 4);
            Wire::transportSendWord(MON_PROTO_VER);
            Wire::transportSendWord(s_caps);
            sendWord32(0);  // The BIOS checksum, which would take most of a second.
            Wire::transportSendEnd();
            return c_answered;
        case MON_READ_MEM:
            if (count < 4) return MON_EBADLEN;
            return readMemory(word32(0), word32(2));
        case MON_GET_REGS:
            Wire::transportSendBegin(MON_REGS, c_regs * 2);
            for (unsigned i = 0; i < c_regs; i++) sendWord32(getRegister(stop, i));
            Wire::transportSendEnd();
            return c_answered;
        case MON_SET_REG:
            if (count < 3) return MON_EBADLEN;
            return setRegister(stop, args[0], word32(1));
        case MON_STOP:
            // It crossed a stop on the wire. If that was not the one it asks
            // for, that one is still to come.
            if (stop.reason != MON_STOP_INTERRUPT) s_stopPending = true;
            return c_answered;
        default:
            return s_vramCommand ? s_vramCommand(type, args, count) : MON_EBADCMD;
    }
}

// Interrupts are off, so this can't go through psyqo::GPU.
int vramCommand(uint16_t type, const uint16_t* args, unsigned count) {
    namespace GPUPort = psyqo::Hardware::GPU;
    if (type == MON_GET_DISPLAY) {
        // The crash screen has 239 lines in each field, from line 2 on.
        const auto region =
            psyqo::Kernel::Internal::crashScreen ? psyqo::Rect{0, 2, 640, 478} : s_gpu->getDisplayRegion();
        Wire::transportSendBegin(MON_DATA, 2 + 6);
        sendWord32(12);
        Wire::transportSendWord(region.pos.x);
        Wire::transportSendWord(region.pos.y);
        Wire::transportSendWord(region.size.w);
        Wire::transportSendWord(region.size.h);
        sendWord32(GPUPort::Ctrl);
        Wire::transportSendEnd();
        return c_answered;
    }
    if (type != MON_READ_VRAM) return MON_EBADCMD;
    if (count < 4) return MON_EBADLEN;
    const uint32_t width = args[2], height = args[3];
    if ((args[0] >= 1024) || (args[1] >= 512) || (width - 1 >= 1024) || (height - 1 >= 512)) return MON_EBADADDR;
    // The frame may still be drawing, and an upload of the program running.
    // After a crash, neither has to end.
    unsigned polls = 1 << 20;
    while ((DMA_CTRL[DMA_GPU].CHCR & 0x01000000) || ((GPUPort::Ctrl & uint32_t(0x14000000)) != 0x14000000)) {
        if (--polls == 0) return MON_EBADSTATE;
    }
    GPUPort::Data = 0xc0000000;
    GPUPort::Data = args[0] | (uint32_t(args[1]) << 16);
    GPUPort::Data = width | (height << 16);
    while ((GPUPort::Ctrl & uint32_t(0x08000000)) == 0);
    for (uint32_t left = width * height; left;) {
        const uint32_t pixels = left > (c_chunk / 2) ? (c_chunk / 2) : left;
        Wire::transportSendBegin(MON_DATA, 2 + pixels);
        sendWord32(pixels * 2);
        for (uint32_t i = 0; i < pixels; i += 2) {
            const uint32_t pair = GPUPort::Data;
            Wire::transportSendWord(pair & 0xffff);
            if (i + 1 < pixels) Wire::transportSendWord(pair >> 16);
        }
        Wire::transportSendEnd();
        left -= pixels;
    }
    return c_answered;
}

// Tells the host about a stop, and serves it until CONT.
void serve(Stop& stop) {
    Wire::transportSendBegin(MON_STOPPED, 7);
    Wire::transportSendWord(stop.reason);
    sendWord32(stop.pc);
    sendWord32(stop.a);
    sendWord32(stop.b);
    // The host sends nothing to a running program but STOP. A small receive FIFO
    // has lost the end of it, and what is left would garble the host's next
    // command. The host sends that one only once it has the checksum of this
    // frame, so whatever is here now is older. A link that always has data must
    // not hold us, hence the limit.
    const auto* driver = psyqo::HostLink::get();
    for (unsigned left = 1024; left && driver->hasData(); left--) {
        if (driver->get() == 0) s_stopPending = true;
    }
    driver->rxClose();
    if (stop.reason == MON_STOP_INTERRUPT) s_stopPending = false;
    Wire::transportSendEnd();

    bool written = false;
    while (true) {
        uint16_t type, words;
        int answer;
        Wire::transportRecvBegin(&type, &words);
        if (type == MON_WRITE_MEM) {
            written = true;
            answer = writeMemory(words);
        } else {
            uint16_t args[c_commandWords];
            for (unsigned i = 0; i < words; i++) {
                const uint16_t w = Wire::transportRecvWord();
                if (i < c_commandWords) args[i] = w;
            }
            if (Wire::transportRecvEnd() != TRANSPORT_OK) {
                answer = MON_ECKSUM;
            } else if (words > c_commandWords) {
                answer = MON_EBADLEN;
            } else if (type == MON_CONT) {
                answer = stop.canResume ? 0 : MON_EBADSTATE;
            } else {
                answer = runCommand(stop, type, args, words);
            }
        }
        if (answer != c_answered) sendStatus(answer);
        if ((type == MON_CONT) && (answer == 0)) break;
    }
    if (written) psyqo::Kernel::flushCache();
}

// For the break handlers. The program goes on at the PC, which vector.s holds
// in $k1. Nothing else uses this register: interrupts are off.
bool serveBreak(uint16_t reason, uint32_t instruction, uint32_t pc) {
    Stop stop = {.reason = reason, .a = instruction, .b = 0, .pc = pc, .canResume = true};
    serve(stop);
    asm volatile("move $k1, %0" : : "r"(stop.pc));
    return true;
}

void sendText(const char* data, size_t size) {
    // A poll takes at least 40 cycles, so this is 77 ms or more: enough for a
    // USB adapter that holds its host's data back for 16 ms.
    constexpr unsigned c_polls = 1 << 16;
    static bool s_stalled = false;
    const auto* driver = psyqo::HostLink::get();
    for (; size; size--) {
        const uint8_t b = *data++;
        // A zero starts a frame.
        if (b == 0) continue;
        // Once given up on, the link has to be ready at once.
        for (unsigned polls = s_stalled ? 1 : c_polls;; polls--) {
            s_stalled = polls == 0;
            if (s_stalled) return;
            // An interrupt handler that prints could take the room between the
            // two calls, and put would then wait for a host that may be gone.
            const uint32_t sr = psyqo::Kernel::Internal::getCop0Status();
            psyqo::Kernel::fastEnterCriticalSection();
            const bool hasRoom = driver->hasRoom();
            if (hasRoom) driver->put(b);
            psyqo::Kernel::Internal::setCop0Status(sr);
            if (hasRoom) break;
        }
    }
}

bool pcdrvBreak(uint32_t code) {
    if ((code < 0x101) || (code > 0x107)) return false;
    const uint32_t epc = readEPC();
    const uint32_t instruction = *reinterpret_cast<const uint32_t*>(epc);
    // A hardware breakpoint also ends up here, with any instruction.
    if ((instruction & 0x3f) != 0x0d) return false;
    if ((savedRegister(c_slots[c_sp]) & 0x1fffffff) < 0x1000) {
        // On the stack of the interrupt handlers. This exception has already
        // overwritten what the interrupted program needs to go on.
        static const char c_message[] = "PCDRV call from an interrupt handler\n";
        sendText(c_message, sizeof(c_message) - 1);
        return false;
    }
    return serveBreak(MON_STOP_BREAKPOINT, instruction, epc);
}

bool exitBreak(uint32_t code) {
    if (code != 0) return false;
    const uint32_t epc = readEPC();
    return serveBreak(MON_STOP_BREAKPOINT, *reinterpret_cast<const uint32_t*>(epc), epc);
}

bool stopBreak(uint32_t code) {
    if (code != c_stopBreak) return false;
    return serveBreak(MON_STOP_INTERRUPT, 0, readEPC() + 4);
}

void requireDriver() {
    psyqo::Kernel::assert(psyqo::HostLink::get() != nullptr, "Monitor: no host link driver installed");
}

[[noreturn]] void crashReport(uint32_t exceptionCode, uint32_t*) {
    const bool isAddressError = (exceptionCode == EXCCODE_ADEL) || (exceptionCode == EXCCODE_ADES);
    Stop stop = {.reason = MON_STOP_FAULT,
                 .a = exceptionCode,
                 .b = isAddressError ? readBadVaddr() : 0,
                 .pc = readEPC(),
                 .canResume = false};
    while (true) serve(stop);
}

}  // namespace

extern "C" {
void psyqoMonitorA0();
size_t psyqoMonitorWrite(int, const char* data, size_t size) {
    sendText(data, size);
    return size;
}
void psyqoMonitorPuts(const char* str) {
    size_t size = 0;
    while (str[size]) size++;
    sendText(str, size);
}
}

void psyqo::Monitor::install() {
    Kernel::Internal::addInitializer([](Application&) {
        if (!Kernel::isKernelTakenOver()) return;
        requireDriver();
        // The takeover may be a later initializer, and writes the A0 vector.
        Kernel::Internal::addInitializer([](Application&) {
            const uintptr_t handler = reinterpret_cast<uintptr_t>(psyqoMonitorA0);
            uint32_t* const vector = reinterpret_cast<uint32_t*>(0x800000a0);
            vector[0] = Mips::Encoder::lui(Mips::Encoder::Reg::T0, handler >> 16);
            vector[1] = Mips::Encoder::ori(Mips::Encoder::Reg::T0, handler & 0xffff);
            vector[2] = Mips::Encoder::jr(Mips::Encoder::Reg::T0);
            vector[3] = Mips::Encoder::nop();
            // B0 no longer has the end of the A0 code in its delay slot.
            vector[5] = Mips::Encoder::nop();
            Kernel::flushCache();
            // These abort if the program has its own, and that text gets to the host now.
            Kernel::setBreakHandler(0, pcdrvBreak);
            Kernel::setBreakHandler(4, exitBreak);
        });
    });
}

void psyqo::Monitor::registerCrashReport() {
    Kernel::Internal::addInitializer([](Application&) {
        if (!Kernel::isKernelTakenOver()) return;
        requireDriver();
        Kernel::Internal::setCrashReport(crashReport);
    });
}

void psyqo::Monitor::registerStop() {
    Kernel::Internal::addInitializer([](Application&) {
        if (!Kernel::isKernelTakenOver()) return;
        requireDriver();
        s_caps |= MON_CAP_STOP;
        Kernel::queuePsyqoBreakHandler(stopBreak);
        Kernel::Internal::addOnFrame([]() {
            if (!s_stopPending) {
                // transportStopPending also starts with this, after saving a lot of registers.
                if (!HostLink::get()->hasData()) return;
                if (!Wire::transportStopPending()) return;
            }
            asm volatile("break 14, %0" : : "i"(c_stopBreak) : "memory");
        });
    });
}

void psyqo::Monitor::registerVRAMCapture() {
    Kernel::Internal::addInitializer([](Application& app) {
        if (!Kernel::isKernelTakenOver()) return;
        requireDriver();
        s_caps |= MON_CAP_VRAM;
        s_gpu = &app.gpu();
        s_vramCommand = vramCommand;
    });
}
