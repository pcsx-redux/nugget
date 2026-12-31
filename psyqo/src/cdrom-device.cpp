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

#include "psyqo/cdrom-device.hh"

#include "common/kernel/events.h"
#include "common/syscalls/syscalls.h"
#include "psyqo/gpu.hh"
#include "psyqo/hardware/cdrom.hh"
#include "psyqo/hardware/cpu.hh"
#include "psyqo/kernel.hh"

void psyqo::CDRomDevice::prepare() {
    // A reply left over from whatever had the drive before this program.
    const uint8_t cause = Hardware::CDRom::Cause;
    if (cause & 7) Hardware::CDRom::Cause = 7;
    if (cause & 0x18) Hardware::CDRom::Cause = 0x18;
    for (unsigned i = 0; i < 16 && (Hardware::CDRom::Ctrl.access() & 0x20); i++) Hardware::CDRom::Response.throwAway();
    Hardware::CPU::IReg.clear(Hardware::CPU::IRQ::CDRom);
    Hardware::CPU::IMask.set(Hardware::CPU::IRQ::CDRom);
    Kernel::enableDma(Kernel::DMA::CDRom);
    eastl::function<void()> callback = [this]() {
        Hardware::CPU::IReg.clear(Hardware::CPU::IRQ::CDRom);
        irq();
    };
    if (Kernel::isKernelTakenOver()) {
        Kernel::queueIRQHandler(Kernel::IRQ::CDRom, eastl::move(callback));
    } else {
        m_event = Kernel::openEvent(EVENT_CDROM, 0x1000, EVENT_MODE_CALLBACK, eastl::move(callback));
        syscall_enableEvent(m_event);
    }
    setVolume(0x80, 0x00, 0x00, 0x80);
}

psyqo::CDRomDevice::~CDRomDevice() { Kernel::abort("CDRomDevice can't be destroyed (yet)"); }

void psyqo::CDRomDevice::switchAction(ActionBase *action) {
    Kernel::assert(m_action == nullptr, "CDRomDevice can only have one action active at a given time");
    m_action = action;
}

void psyqo::CDRomDevice::ActionBase::queueCallbackFromISR(bool success) {
    Kernel::assert(!!m_device->m_callback, "CDRomDevice::queueCallbackFromISR() called with no callback");
    Kernel::queueCallbackFromISR([device = m_device, success]() { device->m_callback(success); });
}

void psyqo::CDRomDevice::irq() {
    bool ranOnce = false;
    while (true) {
        uint8_t cause = Hardware::CDRom::Cause;
        if (ranOnce && ((cause & 15) == 0)) break;
        ranOnce = true;
        // No response to receive (an SCPH-5501 raises one at start, Cause E0h and no reply, after prepare()'s drain).
        if ((cause & 7) == 0) {
            if (cause & 0x18) Hardware::CDRom::Cause = 0x18;
            break;
        }
        // Opening the lid on a spinning drive raises an error nobody asked for. Without an
        // action to hand it to, drop it: the lid shows up in the next getStatus(). With one,
        // it ends that action, whose own reply may still come after it; drop that one too.
        if ((m_action == nullptr) && (((cause & 7) == 5) || (m_lateReply && ((cause & 7) != 0)))) {
            Hardware::CDRom::Cause = 7;
            if (cause & 0x18) Hardware::CDRom::Cause = 0x18;
            for (unsigned i = 0; i < 16 && (Hardware::CDRom::Ctrl.access() & 0x20); i++) {
                Hardware::CDRom::Response.throwAway();
            }
            continue;
        }
        Kernel::assert(m_action != nullptr, "CDRomDevice::irq() called with no action - spurious interrupt?");

        if (cause & 7) {
            Hardware::CDRom::Cause = 7;
        }

        if (cause & 0x18) {
            Hardware::CDRom::Cause = 0x18;
        }

        // A re-entry can find the flags already serviced by the previous pass
        // of this loop; there is nothing to do then.
        if ((cause & 7) == 0) break;

        bool callCallback = false;
        Response response;
        while ((Hardware::CDRom::Ctrl.access() & 0x20) && (response.size() < 16)) {
            response.push_back(Hardware::CDRom::Response);
        }

#ifdef DEBUG_CDROM_RESPONSES
        if (m_blocking) {
            ramsyscall_printf("Got CD-Rom response:");
            for (auto byte : response) {
                ramsyscall_printf(" %02x", byte);
            }
            syscall_puts("\n");
        } else {
            Kernel::queueCallbackFromISR([response]() {
                ramsyscall_printf("Got CD-Rom response:");
                for (auto byte : response) {
                    ramsyscall_printf(" %02x", byte);
                }
                syscall_puts("\n");
            });
        }
#endif

        switch (cause & 7) {
            case 1:
                callCallback = m_action->dataReady(response);
                break;
            case 2:
                callCallback = m_action->complete(response);
                break;
            case 3:
                callCallback = m_action->acknowledge(response);
                break;
            case 4:
                callCallback = m_action->end(response);
                break;
            case 5: {
                if (m_action->isLateError(response)) break;
                // A pending location request will never get its answer now;
                // hand its callback a nullptr and clear it before completing
                // the action, the way a normal end does.
                if (m_pendingGetLocation) m_action->queueGetLocationCallback(false);
                m_action->error(response);
                m_success = false;
                m_lateReply = m_resetWaits = true;
                callCallback = true;
#ifdef DEBUG_CDROM_ERRORS
                m_callback = [callback = eastl::move(m_callback), name = m_action->name(),
                              response = eastl::move(response)](bool) {
                    ramsyscall_printf("Got CD-Rom error during action %s:", name);
                    for (auto byte : response) {
                        ramsyscall_printf(" %02x", byte);
                    }
                    syscall_puts("\n");
                    callback(false);
                };
#endif
            } break;
            default:
                Kernel::abort("CDRomDevice::irq() invoked with unknown cause");
                break;
        }

        if (callCallback) {
            Kernel::assert(!!m_callback, "Wrong CDRomDevice state");
            m_action = nullptr;
            Kernel::dmaAcquireBarrier();
            if (m_blocking) {
                actionComplete();
            } else {
                Kernel::queueCallbackFromISR([this]() { actionComplete(); });
            }
        }
    }
}

psyqo::CDRomDevice::BlockingAction::BlockingAction(CDRomDevice *device, GPU &gpu) : m_device(device), m_gpu(gpu) {
    device->m_blocking = true;
    Hardware::CPU::IMask.clear(Hardware::CPU::IRQ::CDRom);
    Hardware::CPU::flushWriteQueue();
}

psyqo::CDRomDevice::BlockingAction::~BlockingAction() {
    auto device = m_device;
    auto gpu = &m_gpu;
    // A callback or a timer can find the drive idle after this action, and start one that
    // takes long. That one is not waited for: m_blocking is false by then.
    auto busy = [device]() { return (device->m_state != 0) && device->m_blocking; };
    while (busy()) {
        if (Hardware::CPU::IReg.isSet(Hardware::CPU::IRQ::CDRom)) {
            Hardware::CPU::IReg.clear(Hardware::CPU::IRQ::CDRom);
            device->irq();
        }
        if (!busy()) break;
        gpu->pumpCallbacks();
    }
    Kernel::dmaAcquireBarrier();
    device->m_blocking = false;
    Hardware::CPU::IMask.set(Hardware::CPU::IRQ::CDRom);
}

psyqo::CDRomDevice::MaskedIRQ::MaskedIRQ() : m_wasSet(Hardware::CPU::IMask.isSet(Hardware::CPU::IRQ::CDRom)) {
    Hardware::CPU::IMask.clear(Hardware::CPU::IRQ::CDRom);
    Hardware::CPU::flushWriteQueue();
}

psyqo::CDRomDevice::MaskedIRQ::~MaskedIRQ() {
    if (m_wasSet) Hardware::CPU::IMask.set(Hardware::CPU::IRQ::CDRom);
}

void psyqo::CDRomDevice::actionComplete() {
    auto callback = eastl::move(m_callback);
    m_callback = nullptr;
    auto success = m_success;
    m_success = false;
    m_state = 0;
    m_blocking = false;
    callback(success);
}

bool psyqo::CDRomDevice::cancel() {
    // Either the interrupt handler ends the action, or this does. All interrupts are
    // off, since the others queue callbacks as well.
    Kernel::fastEnterCriticalSection();
    const bool cancelled = m_action != nullptr;
    if (cancelled) {
        if (m_pendingGetLocation) m_action->queueGetLocationCallback(false);
        m_action = nullptr;
        m_success = false;
        m_lateReply = m_resetWaits = true;
        Kernel::queueCallbackFromISR([this]() { actionComplete(); });
    }
    Kernel::fastLeaveCriticalSection();
    return cancelled;
}

// Waits until the drive has taken the last command, and answered it. One that is
// sent before that can get lost, and the answer would look like it was its own.
// The interrupt is masked, so the answers have to be acknowledged here. What takes
// long, the second answer of a seek for instance, is not waited for.
void psyqo::CDRomDevice::dropLateReplies() {
    // A turn takes 1 us at the very least. The answer comes up to 82 us after the
    // busy flag cleared. The flag was seen set for up to 6.2 ms. An answer that was
    // held back by the one acknowledged here can take 3.1 ms more.
    unsigned ready = 0;
    unsigned enough = 128;
    for (unsigned i = 0; (i < 32768) && (ready < enough); i++) {
        ready++;
        const uint8_t cause = Hardware::CDRom::Cause;
        if (cause & 7) {
            Hardware::CDRom::Cause = 7;
            ready = 0;
            enough = 4096;
        }
        if (Hardware::CDRom::Ctrl.access() & 0x80) ready = 0;
    }
    for (unsigned i = 0; i < 16 && (Hardware::CDRom::Ctrl.access() & 0x20); i++) Hardware::CDRom::Response.throwAway();
}

void psyqo::CDRomDevice::ActionBase::setCallback(eastl::function<void(bool)> &&callback) {
    auto &deviceCallback = m_device->m_callback;
    Kernel::assert(!deviceCallback && m_device->m_state == 0, "Action setup called with pending action");
    m_device->m_callback = eastl::move(callback);
}
void psyqo::CDRomDevice::ActionBase::setSuccess(bool success) { m_device->m_success = success; }
void psyqo::CDRomDevice::ActionBase::resetSucceeded() {
    m_device->m_success = true;
    m_device->m_resetWaits = false;
}
bool psyqo::CDRomDevice::ActionBase::dataReady(const Response &) {
    // A drive that refused to pause, or was not told to, goes on reading.
    if (m_device->m_lateReply) return false;
    Kernel::abort("Action::dataReady() not implemented - spurious interrupt?");
}
bool psyqo::CDRomDevice::ActionBase::complete(const Response &) {
    Kernel::abort("Action::complete() not implemented - spurious interrupt?");
}
bool psyqo::CDRomDevice::ActionBase::acknowledge(const Response &) {
    Kernel::abort("Action::acknowledge() not implemented - spurious interrupt?");
}
bool psyqo::CDRomDevice::ActionBase::end(const Response &) {
    Kernel::abort("Action::end() not implemented - spurious interrupt?");
}
