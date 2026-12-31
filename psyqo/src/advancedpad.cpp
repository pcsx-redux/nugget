/*

MIT License

Copyright (c) 2025 PCSX-Redux authors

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

#include "psyqo/advancedpad.hh"

#include "common/syscalls/syscalls.h"
#include "psyqo/hardware/cpu.hh"
#include "psyqo/hardware/sio.hh"
#include "psyqo/kernel.hh"
#include "psyqo/sio0-bus.hh"
#include "psyqo/utility-polyfill.h"

using namespace psyqo::Hardware;

void psyqo::AdvancedPad::initialize(PollingMode mode) {
    // Init Pads
    __builtin_memset(m_padData, 0xff, sizeof(m_padData));
    setPollingMode(mode);

    SIO::Ctrl = SIO::Control::CTRL_IR;
    SIO::Baud = 0x88;  // 250kHz
    SIO::Mode = 0xd;   // MUL1, 8bit, no parity, normal polarity
    SIO::Ctrl = 0;

    SIO0Bus::setPollService([](void* pad) { static_cast<AdvancedPad*>(pad)->pollBus(); }, this);

    Kernel::Internal::addOnFrame([this]() {
        readPad();

        if (!m_callback) return;

        processChanges(Pad::Pad1a);
        processChanges(Pad::Pad1b);
        processChanges(Pad::Pad1c);
        processChanges(Pad::Pad1d);
        processChanges(Pad::Pad2a);
        processChanges(Pad::Pad2b);
        processChanges(Pad::Pad2c);
        processChanges(Pad::Pad2d);
    });
}

void psyqo::AdvancedPad::defaultToAnalog(bool enabled) {
    m_defaultToAnalog = enabled;
    if (!enabled) return;
    m_analogUsed = true;
    for (auto& state : m_analogState) {
        // The pads in the middle of it have to get out of configuration mode first.
        if (state == AnalogState::Enter || state == AnalogState::Set || state == AnalogState::Leave) continue;
        state = AnalogState::Requested;
    }
}

// Follows a pad from one poll to the next, and returns the state for the command to send to it.
// Any other state than `Enter`, `Set` and `Leave` is for no command at all.
psyqo::AdvancedPad::AnalogState psyqo::AdvancedPad::updateAnalogState(unsigned padIndex, uint8_t idHi) {
    auto& state = m_analogState[padIndex];
    auto& data = m_padData[padIndex];
    if (data.connected != 0) {
        if (state != AnalogState::Requested) state = AnalogState::Absent;
        return state;
    }
    // Once a pad got configuration commands, 5Ah becomes 00h when its Analog button is pushed.
    // It is 5Ah again after the pad was powered up, or reset itself for not being polled.
    const bool untouched = idHi == 0x5a;
    switch (data.padType) {
        case PadType::ConfigMode:
            // It answers with its sticks in this mode, and this is only for a few polls.
            data.padType = PadType::AnalogPad;
            state = m_defaultToAnalog && state == AnalogState::Enter ? AnalogState::Set : AnalogState::Leave;
            break;
        case PadType::DigitalPad:
            // Digital after `Set` is a pad that reset itself, as it is still in configuration mode otherwise.
            if (m_defaultToAnalog && (state == AnalogState::Requested ||
                                      (untouched && (state == AnalogState::Absent || state == AnalogState::Set ||
                                                     state == AnalogState::Analog)))) {
                state = AnalogState::Enter;
            } else {
                // This is also where a pad without configuration mode gets to after `Enter`.
                state = AnalogState::Digital;
            }
            break;
        case PadType::AnalogPad:
            // Even if it is in analog mode already: only a pad which got commands tells about its button.
            if (m_defaultToAnalog && (state == AnalogState::Requested || (untouched && state == AnalogState::Absent))) {
                state = AnalogState::Enter;
            } else {
                state = AnalogState::Analog;
            }
            break;
        default:
            // Not a pad with a digital mode.
            state = AnalogState::Digital;
            break;
    }
    return state;
}

// Sends one command of the switch to the pads of a port which need one. An SCPH-110 can miss what is sent
// less than 0.4ms after the end of a previous access, so there is only one command per poll, after a wait.
void psyqo::AdvancedPad::updateAnalog(uint8_t port, bool multitap, const uint8_t (&idHi)[4]) {
    static constexpr unsigned wait = 12000;  // About 1ms.
    // Commands reach the pads of a multitap only when it was told to answer as a single pad next.
    const bool ready = !multitap || m_multitapReleased[port];
    bool needed = false;
    // All four slots, even without a multitap: its pads are gone when it was unplugged.
    for (unsigned slot = 0; slot < 4; slot++) {
        const unsigned padIndex = port * 4 + slot;
        const auto before = m_analogState[padIndex];
        const auto state = updateAnalogState(padIndex, idHi[slot]);
        if (state != AnalogState::Enter && state != AnalogState::Set && state != AnalogState::Leave) continue;
        if (!ready) {
            needed = true;
            m_analogState[padIndex] = before;
            continue;
        }
        if (!needed) busyLoop(wait);
        needed = true;
        const uint8_t address = PadSelect + slot;
        bool sent;
        if (state == AnalogState::Enter) {
            // A pad in digital mode only takes five bytes, and one without configuration mode only two.
            sent = sendCommand(port, {address, ToggleConfigMode, 0x00, 0x01, 0x00}) != 0;
        } else if (state == AnalogState::Set) {
            // 1: analog mode, 2: the Analog button still works.
            sent = sendCommand(port, {address, SetLED, 0x00, 0x01, 0x02}) == 8;
        } else {
            sent = sendCommand(port, {address, ToggleConfigMode, 0x00, 0x00, 0x00}) == 8;
        }
        // Try again at the next poll.
        if (!sent) m_analogState[padIndex] = before;
    }
    if (!multitap) return;
    if (!m_multitapReleased[port]) {
        m_multitapReleased[port] = needed;
        return;
    }
    m_multitapReleased[port] = false;
    // Have the multitap answer the next poll with all of its pads again.
    busyLoop(wait);
    sendCommand(port, {PadSelect, ReadPad, 0x01, 0x00, 0x00});
}

// Sends a nine bytes command, stopping at the first one the pad doesn't acknowledge. Returns how many it did.
unsigned psyqo::AdvancedPad::sendCommand(uint8_t port, const uint8_t (&command)[5]) {
    configurePort(port);
    unsigned acknowledged = 0;
    while (true) {
        transceive(acknowledged < sizeof(command) ? command[acknowledged] : 0);
        // The last byte is never acknowledged.
        if (acknowledged == 8 || !waitForAck()) break;
        acknowledged++;
        while (SIO::Stat & SIO::Status::STAT_ACK);  // Wait for ACK to return to high
    }
    SIO::Ctrl = 0;
    return acknowledged;
}

void psyqo::AdvancedPad::configurePort(uint8_t port) {
    SIO::Ctrl = (port * SIO::Control::CTRL_PORTSEL) | SIO::Control::CTRL_DTR;
    SIO::Baud = 0x88;  // 250kHz
    flushRxBuffer();
    SIO::Ctrl |= (SIO::Control::CTRL_TXEN | SIO::Control::CTRL_ACKIRQEN);
    busyLoop(100);  // Required delay for pad stability. 100 cycles gives about 23us before the first clock pulse
}

inline void psyqo::AdvancedPad::flushRxBuffer() {
    // Read once even when nothing is there, like the BIOS pad driver. After a
    // reset, Beetle PSX receives nothing until the data register has been read.
    do {
        SIO::Data.throwAway();
    } while (SIO::Stat & SIO::Status::STAT_RXRDY);
}

uint8_t psyqo::AdvancedPad::outputDefault(unsigned ticks) {
    uint8_t dataOut = 0x00;
    switch (ticks) {
        case 0:
        case 2:
            dataOut = 0x01;
            break;
        case 1:
            dataOut = 0x42;
            break;
    }

    return dataOut;
}

uint8_t psyqo::AdvancedPad::outputMultitap(unsigned ticks, bool requestAll) {
    uint8_t dataOut = 0x00;

    switch (ticks) {
        case 0:  // Pad select
            dataOut = 0x01;
            break;

        case 2:  // Whether the next access is a buffered transfer
            dataOut = requestAll;
            break;

        case 1:   // Initial read command
        case 3:   // Read pad A
        case 11:  // Read pad B
        case 19:  // Read pad C
        case 27:  // Read pad D
            dataOut = 0x42;
            break;
    }

    switch (ticks) {
        case 2:                // Burst speed for idhi
        case 11:               // Burst speed for Pads B-D
            SIO::Baud = 0x22;  // 1MHz
            break;

        case 3:                // Return to normal speed for Pad A
            SIO::Baud = 0x88;  // 250kHz
            break;
    }

    return dataOut;
}

void psyqo::AdvancedPad::processChanges(Pad pad) {
    const unsigned padIndex = toUnderlying(pad);
    bool padConnected = isPadConnected(pad);
    bool wasConnected = m_connected[padIndex];
    if (wasConnected && !padConnected) {
        m_callback(Event{Event::PadDisconnected, pad});
    } else if (!wasConnected && padConnected) {
        m_callback(Event{Event::PadConnected, pad});
    }
    m_connected[padIndex] = padConnected;
    if (!padConnected) return;

    // Note: Data is only 16-bits, but leave these as uint32_t, for codegen
    uint32_t mask = 1;
    uint32_t padData = m_padData[padIndex].buttons;
    uint32_t buttons = m_buttons[padIndex];
    for (int i = 0; i < 16; i++, mask <<= 1) {
        bool buttonPressed = (padData & mask) == 0;
        bool wasButtonPressed = (buttons & mask) == 0;
        if (buttonPressed && !wasButtonPressed) {
            m_callback(Event{Event::ButtonPressed, pad, Button(i)});
        } else if (!buttonPressed && wasButtonPressed) {
            m_callback(Event{Event::ButtonReleased, pad, Button(i)});
        }
    }
    m_buttons[padIndex] = padData;
}

inline uint8_t psyqo::AdvancedPad::transceive(uint8_t dataOut) {
    SIO::Ctrl |= SIO::Control::CTRL_ERRRES;  // Clear error
    CPU::IReg.clear(CPU::IRQ::Controller);   // Clear IRQ

    SIO::Data = dataOut;

    // Wait for transceive to complete and data to populate FIFO
    while (!(SIO::Stat & SIO::Status::STAT_RXRDY));

    // Pull data from FIFO
    return SIO::Data;
}

void psyqo::AdvancedPad::readPad() {
    // The memory card and the pad share the SIO0 bus. Touching SIO0 during a
    // card transfer would corrupt it, so if the bus cannot be polled now, leave
    // the poll pending: the card driver runs it before its next transfer, once
    // the bus is idle (see SIO0Bus).
    if (!SIO0Bus::canPoll()) {
        SIO0Bus::requestPoll();
        return;
    }
    SIO0Bus::clearPendingPoll();
    pollBus();
}

void psyqo::AdvancedPad::pollBus() {
    uint8_t dataIn, dataOut;
    uint8_t portDevType[2] = {PadType::None, PadType::None};

    static constexpr unsigned padDataWidth = sizeof(PadData);
    const unsigned portsToProbeByVSync = m_portsToProbeByVSync;
    uint8_t port = m_portToProbe;

    for (unsigned i = 0; i < portsToProbeByVSync; i++) {
        configurePort(port);

        uint8_t* padData = reinterpret_cast<uint8_t*>(&m_padData[port * 4].packed[0]);
        uint8_t idHi[4] = {0, 0, 0, 0};
        const bool multitapReleased = m_multitapReleased[port];
        // All four entries: the last answer may have been that of a multitap.
        __builtin_memset(padData, 0xff, 4 * sizeof(m_padData[0]));

        for (unsigned ticks = 0, maxTicks = 5; ticks < maxTicks; ticks++) {
            if (portDevType[port] == PadType::Multitap) {
                dataOut = outputMultitap(ticks, !multitapReleased);
            } else {
                dataOut = outputDefault(ticks);
            }
            dataIn = transceive(dataOut);
            // To-do: Check SIO status for errors, abort if necessary

            if (ticks == 2) idHi[0] = dataIn;

            // Set port type and total number of half-words to read
            if (ticks == 2) {
                if (dataIn == 0x5a || dataIn == 0x00) {  // Verify idhi byte
                    // To-do: Implement config mode
                    // If the LED was previously forced off, as is the case with xloader, the pad will return 0x00 for
                    // idhi. Pads that take config commands do this once their Analog button is pushed after one. The
                    // pad will reset after a few seconds of no activity, but we can't wait that long. For now, we can
                    // just ignore this and treat it as a normal pad

                    // Set number of half-words to read
                    maxTicks = portDevType[port] & 0x0f;
                    if (!maxTicks) {
                        maxTicks = 0x10;
                    }
                    maxTicks = (maxTicks * 2) + ticks + 1;

                    padData[0] = 0;
                } else {
                    // Derp? Unknown device type or bad data, stop reading
                    maxTicks = ticks;
                    padData[0] = 0xff;
                    padData[1] = PadType::None;
                }
            }

            if (portDevType[port] == PadType::Multitap) {  // Process data for Multitap device
                const unsigned padIndex = ticks >= 11 ? (ticks - 3) / 8 : 0;

                switch (ticks) {
                        // Unreachable
                        // case 0:
                        // case 1:
                        // break;

                    case 2:
                        // Discard data
                        break;

                    case 4:   // Pad A
                    case 12:  // Pad B
                    case 20:  // Pad C
                    case 28:  // Pad D
                        idHi[padIndex] = dataIn;
                        // 0 = connected, 0x00 being a pad that was configured, as above
                        padData[(padDataWidth * padIndex) + 0] = (dataIn != 0x5a) && (dataIn != 0x00);
                        break;

                    case 3:   // Pad A idlo
                    case 11:  // Pad B idlo
                    case 19:  // Pad C idlo
                    case 27:  // Pad D idlo
                        padData[(padDataWidth * padIndex) + 1] = dataIn;
                        break;

                    default:
                        padData[(padDataWidth * padIndex) + ((ticks - 3) % 8)] = dataIn;
                }
            } else {  // Process data for single device
                switch (ticks) {
                    case 0:  // Discard data
                        break;

                    case 1:
                        portDevType[port] = dataIn;
                        if (dataIn != PadType::Multitap) {
                            padData[1] = dataIn;
                        }
                        break;

                    case 2:  // Set above
                        break;

                    default:
                        padData[ticks - 1] = dataIn;
                }
            }

            // Wait for ACK except on last tick
            if (ticks < (maxTicks - 1)) {
                if (!waitForAck()) {
                    // Timeout waiting for ACK
                    portDevType[port] = PadType::None;
                    for (int padIndex = 0; padIndex < 4; padIndex++) {
                        padData[(padDataWidth * padIndex)] = 0x01;
                    }
                    break;
                }

                while (SIO::Stat & SIO::Status::STAT_ACK);  // Wait for ACK to return to high
            }
        }  // tick loop

        // End transmission
        SIO::Ctrl = 0;

        if (m_analogUsed) updateAnalog(port, portDevType[port] == PadType::Multitap, idHi);
        port ^= 1;
    }  // port loop
    m_portToProbe = port;
    m_pollCount = m_pollCount + 1;
}

inline bool psyqo::AdvancedPad::waitForAck() {
    int cyclesWaited = 0;
    static constexpr int ackTimeout = 0x137;  // 137h = ~105us

    while (!(CPU::IReg.isSet(CPU::IRQ::Controller)) && ++cyclesWaited < ackTimeout);

    if (cyclesWaited >= ackTimeout) {
        // Timeout waiting for ACK
        return false;
    }

    return true;
}
