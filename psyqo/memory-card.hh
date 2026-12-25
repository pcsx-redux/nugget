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

#include <EASTL/functional.h>
#include <stdint.h>

#include <coroutine>

#include "psyqo/task.hh"

namespace psyqo {

class GPU;

/**
 * @brief A low level driver for the PlayStation memory cards.
 *
 * @details This class drives the raw memory card protocol over the SIO0
 * serial bus, the same bus used by the controllers. It exposes the lowest
 * useful unit of the card: the 128-byte sector (also called a "frame").
 * The card is 128KiB total, organized as 1024 sectors of 128 bytes,
 * themselves grouped into 16 blocks of 64 sectors (8KiB each). Block 0
 * holds the directory; blocks 1..15 hold files.
 *
 * This class is intentionally agnostic of the Sony on-card filesystem;
 * see `MemoryCardFileSystem` for a Sony-compatible filesystem built on top
 * of it. It supports both memory card ports.
 *
 * A sector transfer is driven by the Controller interrupt: each acknowledge
 * from the card raises it, and its handler sends the next byte. The interrupt is
 * masked outside of the transfers. As with the rest of psyqo, the class is
 * meant to be used as a singleton, typically held by the `Application`.
 *
 * `AdvancedPad` can be used at the same time: it does not poll while a transfer
 * is in flight (see `SIO0Bus`). `SimplePad` cannot, as the BIOS polls the pads
 * for it on the same bus, whether there is a transfer or not.
 *
 * Following the conventions of `CDRomDevice`, reading and writing come in four
 * forms: a callback variant, a `*Blocking` variant, a coroutine-friendly
 * awaiter, and a `TaskQueue::Task` scheduler. A single sector transfer is
 * short (a few milliseconds), so the blocking variants do not need a `GPU`
 * to pump events. A transfer only starts once the bus has been idle for 263
 * scanlines, about one frame, since the previous one. The blocking variants
 * wait for this too. A transfer that fails in a way that may be temporary is
 * tried up to 3 times.
 */
class MemoryCard {
  public:
    /**
     * @brief The error codes returned by every memory card operation.
     *
     * @details There are never any silent failures: every operation returns
     * one of these, and `errorMessage` turns it into a human readable string.
     */
    enum class Error : uint8_t {
        OK = 0,             ///< No error.
        NoCard,             ///< No card present / no acknowledge on the bus.
        NotFormatted,       ///< Card is present but is not a valid Sony card.
        BadChecksum,        ///< A frame checksum did not match.
        BadSector,          ///< The card reported a bad / out of range sector.
        Timeout,            ///< The card stopped acknowledging mid-transfer.
        Unconnected,        ///< The port could not be selected.
        ProtocolError,      ///< Unexpected response byte from the card.
        DirectoryFull,      ///< No free directory entry for a new file.
        OutOfSpace,         ///< Not enough free blocks for a file.
        FileNotFound,       ///< The requested file does not exist.
        FileExists,         ///< Reserved, not currently returned: writeFile replaces an existing file.
        NameTooLong,        ///< The filename exceeds 20 characters.
        FileTooLarge,       ///< The payload would not fit in 15 blocks.
        SerializeOverflow,  ///< The serialized payload exceeded the buffer.
        BadData,            ///< The payload header / structure is corrupt.
        BadPort,            ///< The port argument is invalid.
    };

    /**
     * @brief The memory card port to talk to.
     */
    enum class Port : unsigned { Port0 = 0, Port1 = 1 };

    // Geometry constants.
    static constexpr uint32_t c_sectorSize = 128;      ///< bytes per sector / frame
    static constexpr uint32_t c_sectorCount = 1024;    ///< sectors per card
    static constexpr uint32_t c_blockSize = 8192;      ///< bytes per block
    static constexpr uint32_t c_blockCount = 16;       ///< blocks per card
    static constexpr uint32_t c_sectorsPerBlock = 64;  ///< sectors per block

    static constexpr uint32_t sectorSize() { return c_sectorSize; }
    static constexpr uint32_t sectorCount() { return c_sectorCount; }
    static constexpr uint32_t blockSize() { return c_blockSize; }
    static constexpr uint32_t blockCount() { return c_blockCount; }

    /**
     * @brief Returns a human readable string for an error code.
     */
    static const char *errorMessage(Error error);

    /**
     * @brief Prepares the SIO0 bus for memory card access.
     *
     * @details Should be called once from `Application::prepare`. It is safe
     * to also use `AdvancedPad` alongside this, but not `SimplePad`.
     */
    void prepare();

    /**
     * @brief Reads a single 128-byte sector synchronously.
     *
     * @param port The port to read from.
     * @param sector The sector index (0..1023).
     * @param buffer A buffer of at least 128 bytes.
     * @return Error::OK on success.
     */
    Error readSectorBlocking(Port port, uint16_t sector, void *buffer);

    /**
     * @brief Writes a single 128-byte sector synchronously.
     *
     * @param port The port to write to.
     * @param sector The sector index (0..1023).
     * @param buffer A buffer of at least 128 bytes.
     * @return Error::OK on success.
     */
    Error writeSectorBlocking(Port port, uint16_t sector, const void *buffer);

    /**
     * @brief Probes the card for presence.
     *
     * @details This reads sector 0, so it takes as long as a read.
     *
     * @param port The port to look at.
     * @return Error::OK if a card answers on the given port, Error::NoCard if
     * nothing does, or the error of the read otherwise, such as Error::Timeout.
     */
    Error probeBlocking(Port port);

    // --- Callback variants -------------------------------------------------
    /**
     * @brief Reads a single 128-byte sector.
     *
     * @details One transfer at a time: from the call until its callback runs,
     * another call of any kind is an error, and asserts.
     *
     * @param port The port to read from.
     * @param sector The sector index (0..1023).
     * @param buffer A buffer of at least 128 bytes. Must stay valid until the
     * callback fires.
     * @param callback Called from the main loop, with the result.
     */
    void readSector(Port port, uint16_t sector, void *buffer, eastl::function<void(Error)> &&callback);

    /**
     * @brief Writes a single 128-byte sector.
     *
     * @details One transfer at a time, as for `readSector`.
     *
     * @param port The port to write to.
     * @param sector The sector index (0..1023).
     * @param buffer A buffer of at least 128 bytes. Must stay valid until the
     * callback fires.
     * @param callback Called from the main loop, with the result.
     */
    void writeSector(Port port, uint16_t sector, const void *buffer, eastl::function<void(Error)> &&callback);

    // --- TaskQueue schedulers ---------------------------------------------

    /**
     * @brief Creates a task which reads a single 128-byte sector.
     *
     * @param port The port of the card.
     * @param sector The sector index (0..1023).
     * @param buffer A buffer of at least 128 bytes. Must stay valid until the
     * task is over.
     * @param resultOut Receives the result, unless it is null.
     * @return A task that can be queued into a `TaskQueue`. It is rejected if
     * the transfer fails.
     */
    TaskQueue::Task scheduleReadSector(Port port, uint16_t sector, void *buffer, Error *resultOut);

    /**
     * @brief Creates a task which writes a single 128-byte sector.
     *
     * @param port The port of the card.
     * @param sector The sector index (0..1023).
     * @param buffer A buffer of at least 128 bytes. Must stay valid until the
     * task is over.
     * @param resultOut Receives the result, unless it is null.
     * @return A task that can be queued into a `TaskQueue`. It is rejected if
     * the transfer fails.
     */
    TaskQueue::Task scheduleWriteSector(Port port, uint16_t sector, const void *buffer, Error *resultOut);

    // --- Coroutine-friendly awaiters --------------------------------------
    struct ReadSectorAwaiter {
        ReadSectorAwaiter(MemoryCard &device, Port port, uint16_t sector, void *buffer)
            : m_device(device), m_port(port), m_sector(sector), m_buffer(buffer) {}
        ~ReadSectorAwaiter() {
            if (m_waiting) m_device.abandonTransfer();
        }
        bool await_ready() {
            m_result = checkSector(m_sector);
            return m_result != Error::OK;
        }
        template <typename U>
        void await_suspend(std::coroutine_handle<U> handle) {
            m_waiting = true;
            m_device.readSector(m_port, m_sector, m_buffer, [handle, this](Error result) {
                m_waiting = false;
                m_result = result;
                handle.resume();
            });
        }
        Error await_resume() { return m_result; }

      private:
        MemoryCard &m_device;
        Port m_port;
        uint16_t m_sector;
        void *m_buffer;
        Error m_result = Error::OK;
        bool m_waiting = false;
    };

    struct WriteSectorAwaiter {
        WriteSectorAwaiter(MemoryCard &device, Port port, uint16_t sector, const void *buffer)
            : m_device(device), m_port(port), m_sector(sector), m_buffer(buffer) {}
        ~WriteSectorAwaiter() {
            if (m_waiting) m_device.abandonTransfer();
        }
        bool await_ready() {
            m_result = checkSector(m_sector);
            return m_result != Error::OK;
        }
        template <typename U>
        void await_suspend(std::coroutine_handle<U> handle) {
            m_waiting = true;
            m_device.writeSector(m_port, m_sector, m_buffer, [handle, this](Error result) {
                m_waiting = false;
                m_result = result;
                handle.resume();
            });
        }
        Error await_resume() { return m_result; }

      private:
        MemoryCard &m_device;
        Port m_port;
        uint16_t m_sector;
        const void *m_buffer;
        Error m_result = Error::OK;
        bool m_waiting = false;
    };

    ReadSectorAwaiter readSector(Port port, uint16_t sector, void *buffer) { return {*this, port, sector, buffer}; }
    WriteSectorAwaiter writeSector(Port port, uint16_t sector, const void *buffer) {
        return {*this, port, sector, buffer};
    }

  private:
    // -- Transport selection -----------------------------------------------
    // The driver has two interchangeable transports for a single sector:
    //   * an interrupt-driven state machine (the default, modelled on the
    //     retail BIOS / openbios sio0 driver), and
    //   * a synchronous busy-polled transport (kept as a proven fallback).
    // If the IRQ transport ever misbehaves on a particular setup, flip this to
    // false to fall back to polling without touching anything else.
    static constexpr bool c_useIrq = true;

    // For the awaiters. A call that fails at once would leave its result in the
    // callback queue, where a destroyed coroutine cannot take it back.
    static Error checkSector(uint16_t sector) { return sector < c_sectorCount ? Error::OK : Error::BadSector; }
    // The transfer goes on without anyone to report to.
    void abandonTransfer() {
        m_userCallback = [](Error) {};
    }

    // -- Retry / dispatch layer --------------------------------------------
    Error singleSectorRead(Port port, uint16_t sector, uint8_t *out);
    Error singleSectorWrite(Port port, uint16_t sector, const uint8_t *in);
    Error readSectorRetried(Port port, uint16_t sector, uint8_t *out);
    Error writeSectorRetried(Port port, uint16_t sector, const uint8_t *in);
    static bool isTransient(Error error);

    // -- Interrupt-driven transport ----------------------------------------
    enum class Action : uint8_t { None, Read, Write };
    enum class StepResult { Continue, Done };

    void installIrqHandler();
    void irq();  // entered on each SIO0 (controller) acknowledge interrupt
    void startTransfer(Action action, Port port, uint16_t sector, void *readBuf, const void *writeBuf);
    void finishTransfer(Error result);
    StepResult readStep();
    StepResult writeStep();
    uint8_t exchangeByte(uint8_t out);  // openbios-style: read previous, send next, ack
    Error irqTransferBlocking(Action action, Port port, uint16_t sector, void *readBuf, const void *writeBuf);
    // A card pulled out mid-transfer sends no more acknowledges, so no interrupt
    // ends the transfer. This runs from the callback queue for as long as an
    // asynchronous transfer is in flight, and ends one that stopped advancing.
    void watchAsyncTransfer();
    int currentStep() const { return *const_cast<const volatile int *>(&m_step); }
    // Asynchronous whole-transfer retry, mirroring the blocking *Retried path:
    // re-issues a transient-failed callback transfer up to c_maxAttempts times
    // before delivering the result. With the first-byte select timing corrected
    // this is a safeguard against the occasional genuine bus glitch, not the
    // primary mechanism, so it should rarely fire.
    void startAsyncAttempt(Action action, Port port, uint16_t sector, void *readBuf, const void *writeBuf);
    void onAsyncAttemptDone(Error result);
    static uint16_t portMask(Port port);

    // -- Polled transport (fallback) ---------------------------------------
    Error doReadSector(Port port, uint16_t sector, uint8_t *out);
    Error doWriteSector(Port port, uint16_t sector, const uint8_t *in);
    void selectPort(Port port);
    void deselect();
    void flushRxBuffer();
    uint8_t transceive(uint8_t dataOut);
    bool waitAck(uint32_t timeout);

    // The inter-transaction recovery window is measured from the last time
    // this driver deselected the bus. stampDeselect() records that moment,
    // recovered() reports whether the window has elapsed since, and
    // recoverBeforeSelect() waits out the remainder with the bus deselected.
    // The blocking and polled paths spin in recoverBeforeSelect(); the async
    // path defers the transfer through queued callbacks instead
    // (startAsyncWhenRecovered), so the CPU stays free for the game.
    void stampDeselect();
    bool recovered() const;
    void recoverBeforeSelect();
    void startAsyncWhenRecovered(Action action, Port port, uint16_t sector, void *readBuf, const void *writeBuf);

    static void busyLoop(unsigned delay) {
        unsigned cycles = 0;
        while (++cycles < delay) asm("");
    }

    // -- Interrupt-driven state --------------------------------------------
    volatile Action m_action = Action::None;
    int m_step = 0;
    Port m_port = Port::Port0;
    uint16_t m_sector = 0;
    uint8_t *m_readBuffer = nullptr;
    const uint8_t *m_writeBuffer = nullptr;
    uint8_t m_runningChecksum = 0;
    uint8_t m_cardChecksum = 0;
    volatile bool m_done = false;
    volatile Error m_result = Error::OK;
    bool m_blocking = false;
    uint32_t m_event = 0;
    // Async retry bookkeeping: the user's callback stays in m_userCallback across
    // the internal retries.
    eastl::function<void(Error)> m_userCallback;
    Action m_retryAction = Action::None;
    unsigned m_attempt = 0;
    // The step watchAsyncTransfer() last saw, the frame it first saw it at, and
    // whether it is in the callback queue already.
    int m_watchedStep = 0;
    uint32_t m_watchedFrame = 0;
    bool m_watching = false;
    // When the bus was last deselected by this driver: the hblank root counter
    // (16 bits, wraps every ~4s) and the vblank frame counter, which settles
    // any wrap ambiguity. Unstamped means no transfer has run since prepare().
    uint32_t m_deselectFrame = 0;
    uint16_t m_deselectHblank = 0;
    volatile bool m_deselectStamped = false;

    // The first (addressing) byte uses this timeout to detect a missing card.
    // It is the one value that is deliberately generous: a present-but-slow
    // real card can take a while to acknowledge the very first byte after the
    // port is selected, and too short a value here is what makes a good card
    // spuriously report "no card". It does not affect mid-transfer timing
    // (a present card acknowledges the first byte well before the limit).
    static constexpr uint32_t c_ackTimeoutShort = 0x4000;
    // Sony cards introduce a ~31000 cycle gap before the acknowledge that
    // follows the seventh byte of a read; the long timeout covers it with a
    // comfortable margin and is also used as the general mid-transfer timeout.
    static constexpr uint32_t c_ackTimeoutLong = 0x40000;
    static constexpr uint32_t c_ackHighTimeout = 0x4000;
    // Settle time after asserting the port select, before the first clock.
    static constexpr unsigned c_selectDelay = 100;
    // Recovery window held with the bus deselected (/CS high) between sector
    // transactions. The retail BIOS gets this for free by pacing each sector on
    // a vblank boundary (~16ms apart); we issue transactions back-to-back, so a
    // slow third-party card can be reselected before it has finished recovering
    // from the previous read and then serve stale (wrong-but-valid) sector data.
    // Counted in hblanks of root counter 1, which psyqo::GPU runs from hblank:
    // 263 hblanks is one NTSC frame, ~16.8ms. Tune down toward the smallest
    // reliable value once a working floor is found on hardware.
    static constexpr uint16_t c_recoveryHblanks = 263;
    // How many times a whole-sector transient failure is retried.
    static constexpr unsigned c_maxAttempts = 3;
    // How long the interrupt-driven transport waits for one acknowledge. The
    // longest documented wait is the ~31000 cycles above, just under 1ms.
    // The blocking path counts turns of its wait loop, so that it also ends
    // with interrupts off. A turn is 13 instructions and two loads from RAM, 20
    // cycles or more, so this is at least 150ms (about 200ms in the emulator).
    static constexpr uint32_t c_stepTimeoutTurns = 0x40000;
    // The asynchronous path counts vblanks: 267ms at 60Hz, 320ms at 50Hz.
    static constexpr uint32_t c_stepTimeoutFrames = 16;
};

}  // namespace psyqo
