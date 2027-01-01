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

#pragma once

#include <EASTL/fixed_vector.h>
#include <EASTL/functional.h>
#include <stdint.h>

#include <concepts>
#include <coroutine>
#include <cstdint>
#include <type_traits>

#include "psyqo/cdrom-commandbuffer.hh"
#include "psyqo/cdrom.hh"
#include "psyqo/msf.hh"
#include "psyqo/suspended-coroutine.hh"
#include "psyqo/task.hh"

namespace psyqo {

class GPU;

namespace Concepts {

template <typename T, typename = void>
struct CDRomDeviceStateEnumHasIdle : std::false_type {};

template <typename T>
struct CDRomDeviceStateEnumHasIdle<T, std::enable_if_t<T::IDLE == T(0)>> : std::true_type {};

template <typename T>
concept IsCDRomDeviceStateEnum =
    std::is_enum_v<T> && std::is_same_v<uint8_t, std::underlying_type_t<T>> && CDRomDeviceStateEnumHasIdle<T>::value;

}  // namespace Concepts

/**
 * @brief A specialization of the CDRom interface.
 *
 * @details This class is a specialization of the CDRom interface, which
 * provides a way to read from the physical CDRom drive of the console.
 * All of the methods in this class are asynchronous, and will call the
 * provided callback when the operation is complete. The class also
 * provides a blocking variant for some of the methods, which can be
 * used to perform the operation synchronously. Note that the blocking
 * variants are only provided for methods that are expected to complete
 * quickly, and should not be used in performance-critical code, as they
 * can still block the system for several milliseconds. The callbacks
 * will be called from the main thread, and have a boolean parameter
 * that indicates whether the operation was successful. Last but not
 * least, the class provides a coroutine-friendly API, which allows
 * the use of the `co_await` keyword to suspend the coroutine until
 * the operation is complete. Destroying a coroutine that waits here
 * means it is not resumed. The operation goes on nonetheless, and what
 * it was given to write to has to live until `isIdle` returns true.
 *
 */
class CDRomDevice final : public CDRom {
  public:
    typedef eastl::fixed_vector<uint8_t, 16, false> Response;

    /**
     * @brief Where the drive is while it plays audio.
     */
    struct PlaybackLocation {
        MSF relative;    ///< The position from the start of the track.
        MSF absolute;    ///< The position from the start of the disc.
        unsigned track;  ///< The track number.
        unsigned index;  ///< The index within the track.
    };

    /**
     * @brief The drive's answer to a disc identification request.
     *
     * @details `region` holds the license string the drive found, such as
     * "SCEA", or zeroes. A console with a modchip reports audio discs the same
     * way as data discs in the older Mode 1 format: `LICENSED`, with a zero `type`.
     */
    struct DiscID {
        enum class Kind : uint8_t {
            NOT_READY,   ///< the lid is open, or the drive is still looking at the disc
            NO_DISC,     ///< there is nothing in the drive
            AUDIO,       ///< a disc with only audio tracks
            UNLICENSED,  ///< a data disc the drive will refuse to read
            LICENSED,    ///< a data disc the drive will read
        };
        Kind kind;       ///< What the drive holds.
        uint8_t type;    ///< 0x20 for a CD-ROM XA disc, 0 for Mode 1 and audio
        char region[4];  ///< The license string, or zeroes.
    };

    struct ResetAwaiter {
        ResetAwaiter(CDRomDevice &device) : m_device(device) {}
        bool await_ready() const { return false; }
        template <typename U>
        void await_suspend(std::coroutine_handle<U> handle) {
            const auto id = m_waiting.suspend(handle);
            m_device.reset([this, id](bool result) {
                if (!SuspendedCoroutine::isWaiting(id)) return;
                m_result = result;
                m_waiting.resume();
            });
        }
        bool await_resume() { return m_result; }

      private:
        CDRomDevice &m_device;
        bool m_result;
        SuspendedCoroutine m_waiting;
    };

    struct GetTOCSizeAwaiter {
        GetTOCSizeAwaiter(CDRomDevice &device) : m_device(device) {}
        bool await_ready() const { return false; }
        template <typename U>
        void await_suspend(std::coroutine_handle<U> handle) {
            const auto id = m_waiting.suspend(handle);
            m_device.getTOCSize(&m_device.m_tocSize, [this, id](bool success) {
                if (!SuspendedCoroutine::isWaiting(id)) return;
                m_result = m_device.m_tocSize;
                m_success = success;
                m_waiting.resume();
            });
        }
        unsigned await_resume() { return m_success ? m_result : 0; }

      private:
        CDRomDevice &m_device;
        unsigned m_result;
        bool m_success;
        SuspendedCoroutine m_waiting;
    };

    struct ReadTOCAwaiter {
        ReadTOCAwaiter(CDRomDevice &device, MSF *toc, unsigned size) : m_device(device), m_toc(toc), m_size(size) {}
        bool await_ready() const { return false; }
        template <typename U>
        void await_suspend(std::coroutine_handle<U> handle) {
            const auto id = m_waiting.suspend(handle);
            m_device.readTOC(m_toc, m_size, [this, id](bool result) {
                if (!SuspendedCoroutine::isWaiting(id)) return;
                m_result = result;
                m_waiting.resume();
            });
        }
        bool await_resume() { return m_result; }

      private:
        CDRomDevice &m_device;
        MSF *m_toc;
        unsigned m_size;
        bool m_result;
        SuspendedCoroutine m_waiting;
    };

    struct MuteAwaiter {
        MuteAwaiter(CDRomDevice &device) : m_device(device) {}
        bool await_ready() const { return false; }
        template <typename U>
        void await_suspend(std::coroutine_handle<U> handle) {
            const auto id = m_waiting.suspend(handle);
            m_device.mute([this, id](bool result) {
                if (!SuspendedCoroutine::isWaiting(id)) return;
                m_result = result;
                m_waiting.resume();
            });
        }
        bool await_resume() { return m_result; }

      private:
        CDRomDevice &m_device;
        bool m_result;
        SuspendedCoroutine m_waiting;
    };

    struct UnmuteAwaiter {
        UnmuteAwaiter(CDRomDevice &device) : m_device(device) {}
        bool await_ready() const { return false; }
        template <typename U>
        void await_suspend(std::coroutine_handle<U> handle) {
            const auto id = m_waiting.suspend(handle);
            m_device.unmute([this, id](bool result) {
                if (!SuspendedCoroutine::isWaiting(id)) return;
                m_result = result;
                m_waiting.resume();
            });
        }
        bool await_resume() { return m_result; }

      private:
        CDRomDevice &m_device;
        bool m_result;
        SuspendedCoroutine m_waiting;
    };

    struct GetPlaybackLocationAwaiter {
        GetPlaybackLocationAwaiter(CDRomDevice &device) : m_device(device) {}
        bool await_ready() const { return false; }
        template <typename U>
        void await_suspend(std::coroutine_handle<U> handle) {
            const auto id = m_waiting.suspend(handle);
            m_device.getPlaybackLocation([this, id](PlaybackLocation *location) {
                if (!SuspendedCoroutine::isWaiting(id)) return;
                m_location = location;
                m_waiting.resume();
            });
        }
        PlaybackLocation *await_resume() { return m_location; }

      private:
        CDRomDevice &m_device;
        PlaybackLocation *m_location;
        SuspendedCoroutine m_waiting;
    };

    struct CommandAwaiter {
        CommandAwaiter(CDRomDevice &device, uint8_t command, const Hardware::CDRom::CDRomCommandBuffer &arguments,
                       uint8_t *status)
            : m_device(device), m_arguments(arguments), m_status(status), m_command(command) {}
        bool await_ready() const { return false; }
        template <typename U>
        void await_suspend(std::coroutine_handle<U> handle) {
            const auto id = m_waiting.suspend(handle);
            m_device.command(m_command, m_arguments, m_status, [this, id](bool result) {
                if (!SuspendedCoroutine::isWaiting(id)) return;
                m_result = result;
                m_waiting.resume();
            });
        }
        bool await_resume() { return m_result; }

      private:
        CDRomDevice &m_device;
        Hardware::CDRom::CDRomCommandBuffer m_arguments;
        uint8_t *m_status;
        uint8_t m_command;
        bool m_result;
        SuspendedCoroutine m_waiting;
    };

    struct GetStatusAwaiter {
        GetStatusAwaiter(CDRomDevice &device, uint8_t *status) : m_device(device), m_status(status) {}
        bool await_ready() const { return false; }
        template <typename U>
        void await_suspend(std::coroutine_handle<U> handle) {
            const auto id = m_waiting.suspend(handle);
            m_device.getStatus(m_status, [this, id](bool result) {
                if (!SuspendedCoroutine::isWaiting(id)) return;
                m_result = result;
                m_waiting.resume();
            });
        }
        bool await_resume() { return m_result; }

      private:
        CDRomDevice &m_device;
        uint8_t *m_status;
        bool m_result;
        SuspendedCoroutine m_waiting;
    };

    struct GetDiscIDAwaiter {
        GetDiscIDAwaiter(CDRomDevice &device, DiscID *id) : m_device(device), m_id(id) {}
        bool await_ready() const { return false; }
        template <typename U>
        void await_suspend(std::coroutine_handle<U> handle) {
            const auto id = m_waiting.suspend(handle);
            m_device.getDiscID(m_id, [this, id](bool result) {
                if (!SuspendedCoroutine::isWaiting(id)) return;
                m_result = result;
                m_waiting.resume();
            });
        }
        bool await_resume() { return m_result; }

      private:
        CDRomDevice &m_device;
        DiscID *m_id;
        bool m_result;
        SuspendedCoroutine m_waiting;
    };

  private:
    struct ActionBase {
        const char *name() const { return m_name; }

      protected:
        ActionBase(const char *const name) : m_name(name) {}
        virtual ~ActionBase() = default;

        virtual bool dataReady(const Response &response);
        virtual bool complete(const Response &response);
        virtual bool acknowledge(const Response &response);
        virtual bool end(const Response &response);
        // The drive answered with an error, which ends the action, unless isLateError() says otherwise.
        virtual void error(const Response &) {}
        // Whether an error is a late answer to something else, and does not end it.
        virtual bool isLateError(const Response &) { return false; }

        void setCallback(eastl::function<void(bool)> &&callback);
        void queueCallbackFromISR(bool success);
        void setSuccess(bool success);
        void resetSucceeded();
        // This isn't really a great way to do this, but it's the best I can come up with
        // that doesn't involve friending a bunch of classes.
        PlaybackLocation *getPendingLocationPtr() const;
        void queueGetLocationCallback(bool success = true);

        friend class CDRomDevice;
        CDRomDevice *m_device = nullptr;
        const char *const m_name = nullptr;
    };

  public:
    virtual ~CDRomDevice();

    /**
     * @brief Prepares the CDRom subsystem.
     *
     * @details This method prepares the kernel and the system for the
     * CDRom subsystem. It should be called once from the application's
     * `prepare` method.
     *
     */
    void prepare();

    /**
     * @brief Resets the CDRom controller.
     *
     * @details This method will reset the CDRom controller. It technically
     * does not need to be called, but it is a good idea to call it when
     * the application starts, in order to ensure that the controller
     * is in a known state.
     *
     * After an error or a `cancel`, the drive may still have answers to give. This
     * waits for the one it owes right away before it starts, which takes some
     * milliseconds, or some 50 when the drive is dead, and then ignores what cannot be
     * an answer to the reset. An error may be one, and ends it with `false`, so when
     * it fails, call it again, a few times at most. One case cannot be told, when
     * what the drive did before completes in the very millisecond it takes the
     * reset: on consoles, resets aimed at that millisecond reported success early in
     * up to 3 of 64 cases, and a reset can fail there and has to be tried again. After
     * an early success, the answer that is still to come
     * is dropped when nothing is in progress by then, but another action takes it
     * for its own.
     *
     * @param callback The callback to call when the reset is complete.
     */
    void reset(eastl::function<void(bool)> &&callback);

    /**
     * @brief Creates a task which resets the CDRom controller. See `reset`.
     */
    TaskQueue::Task scheduleReset();

    /**
     * @brief Resets the CDRom controller.
     *
     * @details This blocks until the operation is over. Timers and callbacks
     * run in the meantime.
     *
     * @return Whether it worked.
     */
    bool resetBlocking(GPU &);
    ResetAwaiter reset() { return {*this}; }

    /**
     * @brief Gives up on the action in progress.
     *
     * @details A drive can fail to answer, a worn one for instance, and an action
     * then stays in progress forever. The device has no notion of time, so the
     * limit is up to the application, typically with a timer of the `GPU` class.
     * It should be longer than the slowest correct answer: `reset` took up to 3.3
     * seconds on a drive whose motor was stopped, and a drive tries for up to a
     * minute before it reports a sector it cannot read.
     *
     * The callback of the action gets `false`, from the main loop like any other
     * completion, so task queues and coroutines go on with their failure path. A
     * pending `getPlaybackLocation` gets a null pointer first. A CDDA playback
     * that has started, and thus called back with `true`, gets `false` as well.
     *
     * The callback has not run yet when this returns. Keep everything it uses,
     * such as the coroutine or the task queue that waits for it, alive until then,
     * even when the program is done with it. Outside of the callback, `isIdle` says
     * when it has run, and the device can be used again. Only the buffers of the
     * action are free as soon as this returns.
     *
     * Without an action in progress, this does nothing. That includes an action
     * that is complete, and whose callback is about to be called: it gets its own
     * result, once. A time limit which can run out in between the actions of
     * a sequence, such as those of the `ISO9660Parser`, has to call this again
     * later, which a periodic timer does.
     *
     * Call it from the main loop, which includes any callback or timer, but never
     * from an interrupt handler. There is no way to call it after a blocking
     * variant that never returns. A timer armed before that still runs meanwhile,
     * and can call it: the blocking variant then fails.
     *
     * Always call `reset` next. This sends nothing to the drive, which may go on
     * with what it was doing, and still answer. Without another action, these
     * answers are dropped, but any action other than `reset` takes them for its
     * own: it then aborts the program, reports a result that is not its own, or
     * never ends. Nothing checks this.
     *
     * @return `true` if this gave up on an action, whose callback will get `false`.
     * `false` if there was none, or if it was already complete.
     */
    bool cancel();

    /**
     * @brief Reads the drive's status byte.
     *
     * @details Bit 1 is set while the motor runs. Bit 4 is set while the lid is
     * open, and stays set in the first status read after it was closed, so a lid
     * opened and closed between two calls is still seen. This works with the lid
     * open, and before the first call to `reset`.
     *
     * @param status Receives the status byte. Must stay valid until the callback fires.
     * @param callback The callback to call when the status is received.
     */
    void getStatus(uint8_t *status, eastl::function<void(bool)> &&callback);

    /**
     * @brief Creates a task which reads the drive's status byte. See
     * `getStatus`.
     */
    TaskQueue::Task scheduleGetStatus(uint8_t *status);

    /**
     * @brief Reads the drive's status byte.
     *
     * @details This blocks until the operation is over. Timers and callbacks
     * run in the meantime.
     *
     * @return Whether it worked.
     */
    bool getStatusBlocking(uint8_t *status, GPU &);
    GetStatusAwaiter getStatus(uint8_t *status) { return {*this, status}; }

    /**
     * @brief Asks the drive what kind of disc it holds.
     *
     * @details Call `reset` first, and again after the lid was opened. `id` is
     * always filled in; the callback gets `true` only for `LICENSED`. When the
     * answer is `NOT_READY`, ask again a bit later.
     *
     * @param id Receives the answer. Must stay valid until the callback fires.
     * @param callback The callback to call when the answer is received.
     */
    void getDiscID(DiscID *id, eastl::function<void(bool)> &&callback);

    /**
     * @brief Creates a task which asks the drive what kind of disc it holds.
     * See `getDiscID`.
     */
    TaskQueue::Task scheduleGetDiscID(DiscID *id);

    /**
     * @brief Asks the drive what kind of disc it holds.
     *
     * @details This blocks until the operation is over. Timers and callbacks
     * run in the meantime.
     *
     * @return Whether the disc is `LICENSED`.
     */
    bool getDiscIDBlocking(DiscID *id, GPU &);
    GetDiscIDAwaiter getDiscID(DiscID *id) { return {*this, id}; }

    /**
     * @brief Reads sectors from the CDRom.
     *
     * @details This method will read a number of sectors from the CDRom
     * drive. The sectors will be read into the provided buffer. Note that
     * only one read operation can be active at a time, and that the
     * `ISO9660Parser` class will call this method to read the filesystem
     * structure, so care must be taken to ensure no other read operation
     * is active when the parser is used.
     *
     * The drive may still be reading after a failed read. Its sectors do not
     * disturb the other actions, but another read could take them for its own
     * and abort, so call `reset` before trying again.
     *
     * @param sector The sector to start reading from, as an LBA.
     * @param count The number of sectors to read.
     * @param buffer The buffer to read the sectors into, of 2048 bytes per
     * sector. Must be 4 bytes aligned.
     * @param callback The callback to call when the read is complete.
     *
     */
    void readSectors(uint32_t sector, uint32_t count, void *buffer, eastl::function<void(bool)> &&callback) override;

    /**
     * @brief Reads sectors from the CDRom.
     *
     * @details This blocks until the operation is over. Timers and callbacks
     * run in the meantime.
     *
     * @return Whether it worked.
     */
    bool readSectorsBlocking(uint32_t sector, uint32_t count, void *buffer, GPU &);

    /**
     * @brief Gets the size of the Table of Contents from the CDRom. Note that
     * while the blocking variant is available because it is a fairly short
     * operation with the CDRom controller, it can still block the system
     * for roughly 2ms, which is a long time in the context of a 33MHz CPU.
     *
     * @param size The pointer to store the size of the TOC, which is the number
     * of the last track. Must stay valid until the callback is called.
     * @param callback The callback to call when the size is retrieved.
     */
    void getTOCSize(unsigned *size, eastl::function<void(bool)> &&callback);

    /**
     * @brief Creates a task which gets the size of the Table of Contents. See
     * `getTOCSize`.
     */
    TaskQueue::Task scheduleGetTOCSize(unsigned *size);

    /**
     * @brief Gets the size of the Table of Contents from the CDRom.
     *
     * @details This blocks until the operation is over. Timers and callbacks
     * run in the meantime.
     *
     * @return The number of the last track, or 0 if it failed.
     */
    unsigned getTOCSizeBlocking(GPU &);
    GetTOCSizeAwaiter getTOCSize() { return {*this}; }

    /**
     * @brief Reads the Table of Contents from the CDRom.
     *
     * @details This method will read the Table of Contents from the CDRom
     * drive. The TOC will be read into the provided buffer. Note that
     * a CD-Rom can have up to 99 tracks, and the TOC will be read into the
     * provided buffer starting at index 1 for the first track. Any tracks
     * that are not present on the CD will not have their MSF structure
     * filled in, so the application should ensure that the buffer is
     * initialized to zero before calling this method. The blocking variant
     * may take a total of 200ms to complete, depending on the number of
     * tracks on the CD.
     *
     * @param toc The buffer to read the TOC into.
     * @param size The size of the buffer, in entries. Should be 100 to hold all possible tracks.
     * @param callback The callback to call when the read is complete.
     */
    void readTOC(MSF *toc, unsigned size, eastl::function<void(bool)> &&callback);

    /**
     * @brief Creates a task which reads the Table of Contents. See `readTOC`.
     */
    TaskQueue::Task scheduleReadTOC(MSF *toc, unsigned size);

    /**
     * @brief Reads the Table of Contents from the CDRom.
     *
     * @details This blocks until the operation is over. Timers and callbacks
     * run in the meantime.
     *
     * @return Whether it worked.
     */
    bool readTOCBlocking(MSF *toc, unsigned size, GPU &);
    ReadTOCAwaiter readTOC(MSF *toc, unsigned size) { return {*this, toc, size}; }

    /**
     * @brief Mutes the CD audio for both CDDA and CDXA.
     *
     * @param callback The callback to call when the mute operation is complete.
     */
    void mute(eastl::function<void(bool)> &&callback);

    /**
     * @brief Creates a task which mutes the CD audio. See `mute`.
     */
    TaskQueue::Task scheduleMute();

    /**
     * @brief Mutes the CD audio for both CDDA and CDXA.
     *
     * @details This blocks until the operation is over. Timers and callbacks
     * run in the meantime.
     */
    void muteBlocking(GPU &);
    MuteAwaiter mute() { return MuteAwaiter(*this); }

    /**
     * @brief Unmutes the CD audio for both CDDA and CDXA.
     *
     * @param callback The callback to call when the unmute operation is complete.
     */
    void unmute(eastl::function<void(bool)> &&callback);

    /**
     * @brief Creates a task which unmutes the CD audio. See `unmute`.
     */
    TaskQueue::Task scheduleUnmute();

    /**
     * @brief Unmutes the CD audio for both CDDA and CDXA.
     *
     * @details This blocks until the operation is over. Timers and callbacks
     * run in the meantime.
     */
    void unmuteBlocking(GPU &);
    UnmuteAwaiter unmute() { return {*this}; }

    /**
     * @brief Begins playing CDDA audio from a given starting point.
     *
     * @details This method will begin playing CDDA audio from a given
     * starting point. The starting point is either a track number or
     * an MSF value. Unlike other APIs here, upon success, the callback
     * will be called *twice*: once when the playback actually started,
     * and once when the playback is complete or paused, which can be
     * after the end of the track, at the end of the disc if the last
     * track is reached, or if the playback is paused or stopped using
     * the `pauseCDDA` or `stopCDDA` methods. The first callback will
     * be called with `true` if the playback started successfully,
     * and `false` if it failed. In the case of failure, the second
     * callback will not be called. The Track variant will stop playback
     * at the end of the track, while the Disc variant will stop playback
     * at the end of the disc. The resume method can be used to resume
     * playback after a pause. Its callback argument will function
     * similarly to the callback argument of the `playCDDA` methods.
     *
     * The sound goes through the CD audio input of the SPU, which psyqo turns
     * on at full volume at startup, see `SPU::initialize`. Only a program that
     * changed that has anything to do for it to be heard.
     *
     * @param start The starting point for playback.
     * @param callback The callback to call when playback starts, and when it is
     * complete.
     */
    void playCDDATrack(MSF start, eastl::function<void(bool)> &&callback);

    /**
     * @brief Plays a CDDA track, and stops at its end. See `playCDDATrack`
     * above.
     *
     * @param track The track to start from. Its number is 1 for the first one.
     * @param callback The callback to call when playback starts, and when it is
     * complete.
     */
    void playCDDATrack(unsigned track, eastl::function<void(bool)> &&callback);

    /**
     * @brief Plays CDDA audio until the end of the disc. See `playCDDATrack`.
     *
     * @param start The starting point for playback.
     * @param callback The callback to call when playback starts, and when it is
     * complete.
     */
    void playCDDADisc(MSF start, eastl::function<void(bool)> &&callback);

    /**
     * @brief Plays CDDA audio from a track until the end of the disc. See
     * `playCDDATrack`.
     *
     * @param track The track to start from. Its number is 1 for the first one.
     * @param callback The callback to call when playback starts, and when it is
     * complete.
     */
    void playCDDADisc(unsigned track, eastl::function<void(bool)> &&callback);

    /**
     * @brief Resumes CDDA playback after `pauseCDDA`. See `playCDDATrack`.
     *
     * @param callback The callback to call when playback starts, and when it is
     * complete.
     */
    void resumeCDDA(eastl::function<void(bool)> &&callback);

    /**
     * @brief Pauses CDDA playback.
     *
     * @details This method will request a pause of the CDDA playback.
     * The callback which was provided to the `playCDDA` method will be
     * called with `true` when the playback is paused successfully.
     * This method can only be called when the CDDA playback is in
     * progress, as indicated by a first successful call of the `playCDDA`
     * callback. It does nothing if no operation is in progress, since the
     * playback may just have ended, and aborts during any other one. Pausing the playback will not
     * stop the CDRom drive motor, which means that another `playCDDA`
     * call will start playing faster than if the motor was stopped.
     *
     * `resumeCDDA` goes on from wherever the head is, in whatever mode the
     * drive is in. After anything else that uses the drive, such as loading
     * a file, that is no longer the song. To load in the middle of one, ask
     * for the location, pause, and start from there again once the drive is
     * idle:
     *
     * @code
     * cdrom.getPlaybackLocation(&m_location, [](auto) {});
     * cdrom.pauseCDDA();
     * // when the playCDDA callback is called for the second time:
     * loader.readFile("LEVEL2.BIN;1", parser, [this](auto &&data) {
     *     cdrom.playCDDATrack(m_location.absolute, ...);
     * });
     * @endcode
     */
    void pauseCDDA();

    /**
     * @brief Stops CDDA playback.
     *
     * @details This method will request a stop of the CDDA playback.
     * It functions similarly to the `pauseCDDA` method, but will stop
     * the CDRom drive motor, which means that another `playCDDA` call
     * will take longer to start playing than if the motor was not stopped.
     */
    void stopCDDA();

    /**
     * @brief Get the Playback location of the CDDA audio.
     *
     * @details This method will request the current playback location
     * of the CDDA audio. The callback will be called with a pointer to
     * a `PlaybackLocation` structure, which will contain the relative
     * and absolute MSF values, the current track number, and the current
     * index. The callback will be called with a null pointer if the
     * location could not be retrieved, which includes any time nothing
     * is playing: before the first call of the `playCDDA` callback, after
     * `pauseCDDA` or `stopCDDA`, or while the drive is reading. Only one
     * request can be pending at a time.
     *
     * @param location If provided, the location will be stored here. The other
     * overload stores it in the device, until the next call.
     * @param callback The callback to call when the location is retrieved.
     */
    void getPlaybackLocation(PlaybackLocation *location, eastl::function<void(PlaybackLocation *)> &&callback);
    void getPlaybackLocation(eastl::function<void(PlaybackLocation *)> &&callback);

    /**
     * @brief Creates a task which gets the playback location of the CDDA audio.
     * See `getPlaybackLocation`.
     */
    TaskQueue::Task scheduleGetPlaybackLocation(PlaybackLocation *location);
    GetPlaybackLocationAwaiter getPlaybackLocation() { return {*this}; }

    /**
     * @brief Sends a command which has no method of its own.
     *
     * @details This is only for commands that take a single interrupt to
     * answer, whether that is an acknowledge or an error. A second one would
     * arrive with nothing waiting for it, which aborts the program.
     *
     * @param command The number of the command.
     * @param arguments The command's arguments, 16 bytes at most.
     * @param status Where to store the first byte of the answer, which usually
     * is the drive's status. The pointer needs to stay valid until then.
     * @param callback The callback to call with the answer. Its argument is
     * `false` if that was an error, or if the lid was opened in the meantime.
     */
    void command(uint8_t command, const Hardware::CDRom::CDRomCommandBuffer &arguments, uint8_t *status,
                 eastl::function<void(bool)> &&callback);
    CommandAwaiter command(uint8_t command, const Hardware::CDRom::CDRomCommandBuffer &arguments, uint8_t *status) {
        return {*this, command, arguments, status};
    }

    /**
     * @brief Set the Volume of the CDDA audio.
     *
     * @details This method will set the volume of the CDDA audio. The
     * volume is set using four values, which represent the volume of
     * the left channel to the left speaker, the right channel to the
     * left speaker, the left channel to the right speaker, and the
     * right channel to the right speaker. The given output value
     * should be in the range of 0 to 128, where 0 is silence and 128
     * is full volume. The values for a given output speaker will be
     * added together, so clipping can occur if the sum of the values
     * is greater than 128. The method can be used at any time, unlike
     * the mute/unmute methods, which can only be used when the drive
     * is idle. The normal volume setting is 0x80, 0x00, 0x00, 0x80.
     *
     * @param leftToLeft The volume of the left channel to the left speaker.
     * @param rightToLeft The volume of the right channel to the left speaker.
     * @param leftToRight The volume of the left channel to the right speaker.
     * @param rightToRight The volume of the right channel to the right speaker.
     */
    void setVolume(uint8_t leftToLeft, uint8_t rightToLeft, uint8_t leftToRight, uint8_t rightToRight);

    /**
     * @brief Sends a test command to the CDRom mech
     *
     * @details The answer of the drive is not available. See `command` for one
     * which returns its first byte.
     *
     * @param commandBuffer The arguments of the command, the first one being the
     * number of the test.
     * @param callback The callback to call when the command operation is complete.
     */
    void test(const psyqo::Hardware::CDRom::CDRomCommandBuffer &commandBuffer, eastl::function<void(bool)> &&callback);

    /**
     * @brief Creates a task which sends a test command to the CDRom mech.
     *
     * @details The arguments are kept in one place for all of the tasks, so
     * only one of these tasks can be pending at a time.
     *
     * @param commandBuffer The arguments of the command.
     */
    TaskQueue::Task scheduleTest(const psyqo::Hardware::CDRom::CDRomCommandBuffer &commandBuffer);

    /**
     * @brief Sends a test command to the CDRom mech.
     *
     * @details This blocks until the operation is over. Timers and callbacks
     * run in the meantime.
     */
    void testBlocking(GPU &, const psyqo::Hardware::CDRom::CDRomCommandBuffer &commandBuffer);

    /**
     * @brief The action base class for the internal state machine.
     *
     * @details This class is meant to be extended by the various actions
     * that the CDRom device can perform. It provides a framework for
     * the state machine that is used to perform various operations.
     * While it is public, it is not meant to be used directly by the
     * application, and should only be used by the CDRomDevice class.
     *
     */
    template <Concepts::IsCDRomDeviceStateEnum S>
    class Action : public ActionBase {
      protected:
        Action(const char *const name) : ActionBase(name) {}
        void registerMe(CDRomDevice *device) {
            // First, since a late sector can come in as soon as there is an action.
            m_device = device;
            device->switchAction(this);
        }

        void setState(S state) { m_device->m_state = static_cast<uint8_t>(state); }
        S getState() const { return static_cast<S>(m_device->m_state); }
    };

    /**
     * @brief Checks if the CDROM device is in idle state.
     *
     * @details Starting an operation while another one is in progress aborts.
     * This is false until the callback of the last operation is called, and true
     * again inside of that callback.
     *
     */
    [[nodiscard]] bool isIdle() const { return (m_state == 0) && !m_callback; }

    /**
     * @brief Sets the speed sector reads run at. Double unless told otherwise.
     *
     * @details Takes effect at the next read.
     *
     * @param doubleSpeed Whether to read at double speed.
     */
    void setDoubleSpeed(bool doubleSpeed) { m_doubleSpeed = doubleSpeed; }
    [[nodiscard]] bool isDoubleSpeed() const { return m_doubleSpeed; }

  private:
    void switchAction(ActionBase *action);
    void irq();
    void actionComplete();
    void dropLateReplies();

    friend class ActionBase;

    eastl::function<void(bool)> m_callback;
    eastl::function<void(PlaybackLocation *)> m_locationCallback;
    PlaybackLocation m_locationStorage;
    PlaybackLocation *m_locationPtr = nullptr;
    unsigned m_tocSize = 0;
    uint32_t m_event = 0;
    ActionBase *m_action = nullptr;
    uint8_t m_state = 0;
    bool m_doubleSpeed = true;
    bool m_success = false;
    bool m_blocking = false;
    bool m_pendingGetLocation = false;
    // The drive may still answer something that nothing waits for anymore. This stays
    // set, since it only allows such an answer to be dropped.
    bool m_lateReply = false;
    // The same, until a reset has succeeded: the next one waits for that answer first.
    bool m_resetWaits = false;

    struct BlockingAction {
        BlockingAction(CDRomDevice *, GPU &);
        ~BlockingAction();

      private:
        CDRomDevice *m_device;
        GPU &m_gpu;
    };

    // Keeps the interrupt out while a command is sent: one that comes in between
    // would select another register bank, and the command would be lost. Leaves the
    // interrupt as it was, since a timer can start an action in the middle of a
    // blocking one, which has it masked.
    struct MaskedIRQ {
        MaskedIRQ();
        ~MaskedIRQ();

      private:
        const bool m_wasSet;
    };
};

}  // namespace psyqo
