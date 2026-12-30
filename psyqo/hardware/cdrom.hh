/*

MIT License

Copyright (c) 2023 PCSX-Redux authors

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

#include <concepts>
#include <type_traits>

#include "psyqo/cdrom-commandbuffer.hh"
#include "psyqo/hardware/hwregs.hh"

namespace psyqo::Hardware::CDRom {

/**
 * @brief The commands of the CD-ROM drive.
 *
 * @details `CDRomDevice` sends them. Sending one directly interferes with it.
 */
enum class CDL : uint8_t {
    SYNC = 0,
    NOP = 1,
    SETLOC = 2,
    PLAY = 3,
    FORWARD = 4,
    BACKWARD = 5,
    READN = 6,
    STANDBY = 7,
    STOP = 8,
    PAUSE = 9,
    INIT = 10,
    MUTE = 11,
    UNMUTE = 12,
    SETFILTER = 13,
    SETMODE = 14,
    GETMODE = 15,
    GETLOCL = 16,
    GETLOCP = 17,
    READT = 18,  ///< SetSession
    GETTN = 19,
    GETTD = 20,
    SEEKL = 21,
    SEEKP = 22,
    SETCLOCK = 23,  ///< Not implemented by the drive, returns an error
    GETCLOCK = 24,  ///< Not implemented by the drive, returns an error
    TEST = 25,
    GETID = 26,
    READS = 27,
    RESET = 28,
    GETQ = 29,
    READTOC = 30,
};

/**
 * @brief The bank select when written, and the status of the controller when
 * read.
 */
extern Hardware::Register<0x0800, uint8_t, WriteQueue::Bypass> Ctrl;

/**
 * @brief The response of the drive when read. The use of writes depends on the
 * bank: in bank 0, this is the command register.
 */
extern Hardware::Register<0x0801, uint8_t, WriteQueue::Bypass> Response;

/**
 * @brief The data of the sector when read. The use of writes depends on the
 * bank: in bank 0, this is the parameter FIFO.
 */
extern Hardware::Register<0x0802, uint8_t, WriteQueue::Bypass> Fifo;

/**
 * @brief The request, interrupt and volume registers, depending on the bank.
 */
extern Hardware::Register<0x0803, uint8_t, WriteQueue::Bypass> InterruptControl;

template <typename Reg, unsigned m>
struct Access {
    static volatile uint8_t& access(int index = 0) {
        Ctrl = m;
        return Reg::access(index);
    }
    static volatile uint8_t* accessPtr(int index = 0) {
        Ctrl = m;
        return Reg::accessPtr(index);
    }
};

/**
 * @brief Sends commands to the drive.
 *
 * @details This does not wait for the previous command to be over, and selects
 * bank 0.
 */
struct CommandFifo {
    /**
     * @brief Sends a command with the arguments of a buffer.
     */
    void send(CDL cmd, const CDRomCommandBuffer& commandBuffer) {
        Ctrl = 0;
        for (unsigned i = 0; i < commandBuffer.size; i++) {
            Fifo = commandBuffer.buffer[i];
        }
        Response = static_cast<uint8_t>(cmd);
    }

    /**
     * @brief Sends a command without arguments.
     */
    void send(CDL cmd) {
        Ctrl = 0;
        Response = static_cast<uint8_t>(cmd);
    }

    /**
     * @brief Sends a command with the given arguments, each cut to 8 bits.
     */
    template <typename... Args>
    void send(CDL cmd, Args... args) {
        Ctrl = 0;
        recursiveSend(args...);
        Response = static_cast<uint8_t>(cmd);
    }

  private:
    void recursiveSend(uint8_t arg) { Fifo = arg; }
    template <typename... Args>
    void recursiveSend(uint8_t arg, Args... args) {
        Fifo = arg;
        recursiveSend(args...);
    }
};

/**
 * @brief What to send commands with.
 */
extern CommandFifo Command;

/**
 * @brief Bank 0: requests the data of a sector.
 */
extern Register<0, uint8_t, WriteQueue::Bypass, Access<BasicAccess<0x0803, 0xbf801000, uint8_t>, 0>> DataRequest;
/**
 * @brief Bank 1: the mask of the interrupt flags.
 *
 * @details Write only: reading this address returns the data FIFO.
 */
extern Register<0, uint8_t, WriteQueue::Bypass, Access<BasicAccess<0x0802, 0xbf801000, uint8_t>, 1>> CauseMask;

/**
 * @brief Bank 1: the interrupt flags. Writing a 1 acknowledges a flag.
 */
extern Register<0, uint8_t, WriteQueue::Bypass, Access<BasicAccess<0x0803, 0xbf801000, uint8_t>, 1>> Cause;

/**
 * @brief Bank 2: the volume of the left CD channel to the left speaker, 0x80
 * being 100%.
 */
extern Register<0, uint8_t, WriteQueue::Bypass, Access<BasicAccess<0x0802, 0xbf801000, uint8_t>, 2>> LeftToLeftVolume;

/**
 * @brief Bank 2: the volume of the left CD channel to the right speaker.
 */
extern Register<0, uint8_t, WriteQueue::Bypass, Access<BasicAccess<0x0803, 0xbf801000, uint8_t>, 2>> LeftToRightVolume;

/**
 * @brief Bank 3: the volume of the right CD channel to the right speaker.
 */
extern Register<0, uint8_t, WriteQueue::Bypass, Access<BasicAccess<0x0801, 0xbf801000, uint8_t>, 3>> RightToRightVolume;

/**
 * @brief Bank 3: the volume of the right CD channel to the left speaker.
 */
extern Register<0, uint8_t, WriteQueue::Bypass, Access<BasicAccess<0x0802, 0xbf801000, uint8_t>, 3>> RightToLeftVolume;

/**
 * @brief Bank 3: applies the volumes, and mutes the ADPCM audio.
 */
extern Register<0, uint8_t, WriteQueue::Bypass, Access<BasicAccess<0x0803, 0xbf801000, uint8_t>, 3>> VolumeSettings;

}  // namespace psyqo::Hardware::CDRom
