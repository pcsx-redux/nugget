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

#include <EASTL/atomic.h>

#include "psyqo/cdrom-device.hh"
#include "psyqo/hardware/cdrom.hh"
#include "psyqo/kernel.hh"

namespace {

enum class GetStatusActionState : uint8_t {
    IDLE,
    GETSTATUS,
};

// Any command with a single answer, which is what the status is too.
class GetStatusAction : public psyqo::CDRomDevice::Action<GetStatusActionState> {
  public:
    GetStatusAction() : Action("GetStatusAction") {}
    void start(psyqo::CDRomDevice *device, psyqo::Hardware::CDRom::CDL command,
               const psyqo::Hardware::CDRom::CDRomCommandBuffer &arguments, uint8_t *status,
               eastl::function<void(bool)> &&callback) {
        psyqo::Kernel::assert(device->isIdle(), "CDRomDevice::getStatus() called while another action is in progress");
        registerMe(device);
        setCallback(eastl::move(callback));
        setState(GetStatusActionState::GETSTATUS);
        m_status = status;
        eastl::atomic_signal_fence(eastl::memory_order_release);
        psyqo::Hardware::CDRom::Cause = 0x1f;
        psyqo::Hardware::CDRom::CauseMask = 0x1f;
        psyqo::Hardware::CDRom::Command.send(command, arguments);
    }
    bool acknowledge(const psyqo::CDRomDevice::Response &response) override {
        *m_status = response.empty() ? 0 : response[0];
        setSuccess(!response.empty());
        return true;
    }
    void error(const psyqo::CDRomDevice::Response &response) override {
        *m_status = response.empty() ? 0 : response[0];
    }

  private:
    uint8_t *m_status = nullptr;
};

GetStatusAction s_getStatusAction;

enum class GetDiscIDActionState : uint8_t {
    IDLE,
    GETID,
    GETID_ACK,
};

class GetDiscIDAction : public psyqo::CDRomDevice::Action<GetDiscIDActionState> {
    using DiscID = psyqo::CDRomDevice::DiscID;

  public:
    GetDiscIDAction() : Action("GetDiscIDAction") {}
    void start(psyqo::CDRomDevice *device, DiscID *id, eastl::function<void(bool)> &&callback) {
        psyqo::Kernel::assert(device->isIdle(), "CDRomDevice::getDiscID() called while another action is in progress");
        registerMe(device);
        setCallback(eastl::move(callback));
        setState(GetDiscIDActionState::GETID);
        *id = {};
        m_id = id;
        eastl::atomic_signal_fence(eastl::memory_order_release);
        psyqo::Hardware::CDRom::Command.send(psyqo::Hardware::CDRom::CDL::GETID);
    }
    bool acknowledge(const psyqo::CDRomDevice::Response &) override {
        psyqo::Kernel::assert(getState() == GetDiscIDActionState::GETID,
                              "GetDiscIDAction got CDROM acknowledge in wrong state");
        setState(GetDiscIDActionState::GETID_ACK);
        return false;
    }
    bool complete(const psyqo::CDRomDevice::Response &response) override {
        psyqo::Kernel::assert(getState() == GetDiscIDActionState::GETID_ACK,
                              "GetDiscIDAction got CDROM complete in wrong state");
        parse(response, DiscID::Kind::LICENSED);
        setSuccess(m_id->kind == DiscID::Kind::LICENSED);
        return true;
    }
    void error(const psyqo::CDRomDevice::Response &response) override { parse(response, DiscID::Kind::UNLICENSED); }

  private:
    void parse(const psyqo::CDRomDevice::Response &response, DiscID::Kind kind) {
        // The answers about a disc are 8 bytes. A lid that is open and a drive that
        // is not done yet both give the short form, with an error code second.
        if (response.size() < 8) {
            m_id->kind = DiscID::Kind::NOT_READY;
            return;
        }
        const uint8_t flags = response[1];
        m_id->type = response[2];
        for (unsigned i = 0; i < 4; i++) m_id->region[i] = response[4 + i];
        if (flags & 0x40) {
            kind = DiscID::Kind::NO_DISC;
        } else if ((flags & 0x10) && (m_id->type == 0)) {
            kind = DiscID::Kind::AUDIO;
        }
        m_id->kind = kind;
    }

    DiscID *m_id = nullptr;
};

GetDiscIDAction s_getDiscIDAction;

}  // namespace

void psyqo::CDRomDevice::getStatus(uint8_t *status, eastl::function<void(bool)> &&callback) {
    Kernel::assert(m_callback == nullptr, "CDRomDevice::getStatus called with pending action");
    MaskedIRQ masked;
    s_getStatusAction.start(this, Hardware::CDRom::CDL::NOP, {}, status, eastl::move(callback));
}

void psyqo::CDRomDevice::command(uint8_t command, const Hardware::CDRom::CDRomCommandBuffer &arguments, uint8_t *status,
                                 eastl::function<void(bool)> &&callback) {
    Kernel::assert(m_callback == nullptr, "CDRomDevice::command called with pending action");
    MaskedIRQ masked;
    s_getStatusAction.start(this, static_cast<Hardware::CDRom::CDL>(command), arguments, status, eastl::move(callback));
}

psyqo::TaskQueue::Task psyqo::CDRomDevice::scheduleGetStatus(uint8_t *status) {
    return TaskQueue::Task(
        [this, status](auto task) { getStatus(status, [task](bool success) { task->complete(success); }); });
}

bool psyqo::CDRomDevice::getStatusBlocking(uint8_t *status, GPU &gpu) {
    Kernel::assert(m_callback == nullptr, "CDRomDevice::getStatusBlocking called with pending action");
    bool success = false;
    {
        BlockingAction blocking(this, gpu);
        s_getStatusAction.start(this, Hardware::CDRom::CDL::NOP, {}, status,
                                [&success](bool success_) { success = success_; });
    }
    return success;
}

void psyqo::CDRomDevice::getDiscID(DiscID *id, eastl::function<void(bool)> &&callback) {
    Kernel::assert(m_callback == nullptr, "CDRomDevice::getDiscID called with pending action");
    MaskedIRQ masked;
    s_getDiscIDAction.start(this, id, eastl::move(callback));
}

psyqo::TaskQueue::Task psyqo::CDRomDevice::scheduleGetDiscID(DiscID *id) {
    return TaskQueue::Task([this, id](auto task) { getDiscID(id, [task](bool success) { task->complete(success); }); });
}

bool psyqo::CDRomDevice::getDiscIDBlocking(DiscID *id, GPU &gpu) {
    Kernel::assert(m_callback == nullptr, "CDRomDevice::getDiscIDBlocking called with pending action");
    bool success = false;
    {
        BlockingAction blocking(this, gpu);
        s_getDiscIDAction.start(this, id, [&success](bool success_) { success = success_; });
    }
    return success;
}
