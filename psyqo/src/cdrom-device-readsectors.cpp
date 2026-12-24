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

#include <EASTL/atomic.h>

#include "common/hardware/dma.h"
#include "psyqo/cdrom-device.hh"
#include "psyqo/hardware/cdrom.hh"
#include "psyqo/hardware/sbus.hh"
#include "psyqo/kernel.hh"
#include "psyqo/msf.hh"

namespace {

enum class ReadSectorsActionState : uint8_t {
    IDLE,
    SETLOC,
    SETMODE,
    READ,
    READ_ACK,
    PAUSE,
    PAUSE_ACK,
};

class ReadSectorsAction : public psyqo::CDRomDevice::Action<ReadSectorsActionState> {
  public:
    ReadSectorsAction() : Action("ReadSectorsAction") {}
    void start(psyqo::CDRomDevice *device, uint32_t sector, uint32_t count, void *buffer,
               eastl::function<void(bool)> &&callback) {
        psyqo::Kernel::assert(device->isIdle(),
                              "CDRomDevice::readSectors() called while another action is in progress");
        // The DMA moves whole words, to an address that is a multiple of 4.
        psyqo::Kernel::assert((reinterpret_cast<uintptr_t>(buffer) & 3) == 0,
                              "CDRomDevice::readSectors() needs a buffer that is 4 bytes aligned");
        registerMe(device);
        setCallback(eastl::move(callback));
        setState(ReadSectorsActionState::SETLOC);
        m_count = count;
        m_ptr = reinterpret_cast<uint8_t *>(buffer);
        m_mode = device->isDoubleSpeed() ? 0x80 : 0;
        eastl::atomic_signal_fence(eastl::memory_order_release);
        psyqo::MSF msf(sector + 150);
        uint8_t bcd[3];
        msf.toBCD(bcd);
        psyqo::Hardware::CDRom::Command.send(psyqo::Hardware::CDRom::CDL::SETLOC, bcd[0], bcd[1], bcd[2]);
    }
    bool dataReady(const psyqo::CDRomDevice::Response &) override {
        // A sector can land behind the Pause when the last interrupt was served late.
        if (getState() == ReadSectorsActionState::PAUSE || getState() == ReadSectorsActionState::PAUSE_ACK) {
            psyqo::Hardware::CDRom::Ctrl.throwAway();
            psyqo::Hardware::CDRom::DataRequest = 0;
            psyqo::Hardware::CDRom::InterruptControl.throwAway();
            return false;
        }
        psyqo::Kernel::assert(getState() == ReadSectorsActionState::READ_ACK,
                              "ReadSectorsAction got CDROM dataReady in wrong state");
        psyqo::Hardware::CDRom::Ctrl.throwAway();
        psyqo::Hardware::CDRom::DataRequest = 0;
        psyqo::Hardware::CDRom::InterruptControl.throwAway();
        psyqo::Hardware::CDRom::DataRequest = 0x80;
        psyqo::Hardware::SBus::Dev5Ctrl = 0x20943;
        // 32 cycles per word. With 0x132c, which the BIOS uses, it takes 68.
        psyqo::Hardware::SBus::ComCtrl = 0x1323;
        DMA_CTRL[DMA_CDROM].MADR = reinterpret_cast<uintptr_t>(m_ptr);
        DMA_CTRL[DMA_CDROM].BCR = 512 | 0x10000;
        psyqo::Kernel::dmaReleaseBarrier();
        DMA_CTRL[DMA_CDROM].CHCR = 0x11000000;
        // The DMA keeps the bus to its end, so this costs no time. The SPU loses
        // half of the 32-bit writes to its registers with 0x1323 and none with 0x132c.
        while (DMA_CTRL[DMA_CDROM].CHCR & 0x01000000);
        psyqo::Hardware::SBus::ComCtrl = 0x132c;
        m_ptr += 2048;
        if (--m_count == 0) {
            setState(ReadSectorsActionState::PAUSE);
            psyqo::Hardware::CDRom::Command.send(psyqo::Hardware::CDRom::CDL::PAUSE);
        }
        eastl::atomic_signal_fence(eastl::memory_order_release);
        return false;
    }
    bool complete(const psyqo::CDRomDevice::Response &) override {
        psyqo::Kernel::assert(getState() == ReadSectorsActionState::PAUSE_ACK,
                              "ReadSectorsAction got CDROM complete in wrong state");
        setSuccess(true);
        return true;
    }
    bool acknowledge(const psyqo::CDRomDevice::Response &) override {
        switch (getState()) {
            case ReadSectorsActionState::SETLOC:
                setState(ReadSectorsActionState::SETMODE);
                psyqo::Hardware::CDRom::Command.send(psyqo::Hardware::CDRom::CDL::SETMODE, m_mode);
                break;
            case ReadSectorsActionState::SETMODE:
                setState(ReadSectorsActionState::READ);
                psyqo::Hardware::CDRom::Command.send(psyqo::Hardware::CDRom::CDL::READN);
                break;
            case ReadSectorsActionState::READ:
                setState(ReadSectorsActionState::READ_ACK);
                break;
            case ReadSectorsActionState::PAUSE:
                setState(ReadSectorsActionState::PAUSE_ACK);
                break;
            default:
                psyqo::Kernel::abort("ReadSectorsAction got CDROM acknowledge in wrong state");
                break;
        }
        return false;
    }

  private:
    uint32_t m_count = 0;
    uint8_t *m_ptr = nullptr;
    uint8_t m_mode = 0x80;
};

ReadSectorsAction s_readSectorsAction;

}  // namespace

void psyqo::CDRomDevice::readSectors(uint32_t sector, uint32_t count, void *buffer,
                                     eastl::function<void(bool)> &&callback) {
    Kernel::assert(m_callback == nullptr, "CDRomDevice::readSectors called with pending action");
    if (count == 0) {
        // Nothing to read. Deliver success through the normal completion path,
        // so the callback runs from the main loop like a finished read's would.
        m_callback = eastl::move(callback);
        m_success = true;
        Kernel::queueCallback([this]() { actionComplete(); });
        return;
    }
    MaskedIRQ masked;
    s_readSectorsAction.start(this, sector, count, buffer, eastl::move(callback));
}

bool psyqo::CDRomDevice::readSectorsBlocking(uint32_t sector, uint32_t count, void *buffer, GPU &gpu) {
    Kernel::assert(m_callback == nullptr, "CDRomDevice::readSectorsBlocking called with pending action");
    if (count == 0) return true;
    bool success = false;
    {
        BlockingAction blocking(this, gpu);
        s_readSectorsAction.start(this, sector, count, buffer, [&success](bool success_) { success = success_; });
    }
    return success;
}
