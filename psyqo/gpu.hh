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

#include <EASTL/array.h>
#include <EASTL/atomic.h>
#include <EASTL/fixed_list.h>
#include <EASTL/functional.h>
#include <EASTL/utility.h>
#include <stdint.h>

#include <coroutine>

#include "psyqo/fragment-concept.hh"
#include "psyqo/hardware/gpu.hh"
#include "psyqo/kernel.hh"
#include "psyqo/ordering-table.hh"
#include "psyqo/primitive-concept.hh"
#include "psyqo/primitives/common.hh"
#include "psyqo/primitives/control.hh"
#include "psyqo/primitives/misc.hh"
#include "psyqo/shared.hh"

/**
 * @brief The vsync counter. Use `GPU::getLiveFrameCount` to read it.
 *
 * @details The VBlank interrupt increments it: the takeover exception handler
 * (vector.s) directly, the BIOS event through GPU.
 */
extern "C" uint32_t psyqoFrameCounter;

namespace psyqo {

namespace timer_literals {

/**
 * @brief Literal operators for time units.
 *
 * @details These operators can be used to specify time units suitable
 * for the GPU's `armTimer` and `armPeriodicTimer` methods. For example,
 * `gpu().armPeriodicTimer(1_s, callback)` will create a timer that
 * fires every second. `armTimer` takes a point in time instead of a
 * duration, so it needs `gpu().now() + 1_s`.
 *
 * They all return microseconds, in 32 bits: at most 4294 seconds. `_ns`
 * drops what is less than a microsecond.
 */
consteval uint32_t operator""_ns(unsigned long long int value) { return value / 1'000; }

/**
 * @brief A number of microseconds, in microseconds.
 */
consteval uint32_t operator""_us(unsigned long long int value) { return value; }

/**
 * @brief A number of milliseconds, in microseconds.
 */
consteval uint32_t operator""_ms(unsigned long long int value) { return value * 1'000; }

/**
 * @brief A number of seconds, in microseconds.
 */
consteval uint32_t operator""_s(unsigned long long int value) { return value * 1'000'000; }

/**
 * @brief A number of nanoseconds, in microseconds.
 */
consteval uint32_t operator""_ns(long double value) { return value / 1'000; }

/**
 * @brief A number of microseconds, in microseconds.
 */
consteval uint32_t operator""_us(long double value) { return value; }

/**
 * @brief A number of milliseconds, in microseconds.
 */
consteval uint32_t operator""_ms(long double value) { return value * 1'000; }

/**
 * @brief A number of seconds, in microseconds.
 */
consteval uint32_t operator""_s(long double value) { return value * 1'000'000; }

}  // namespace timer_literals

/**
 * @brief The singleton GPU class.
 *
 * @details This class shouldn't be instantiated directly. It is a singleton instantiated
 * within the `Application` class, and accessed using the `gpu` method. It contains
 * the current state of the psyqo renderer, and provides various helpers for rendering.
 */

class GPU {
    struct TimerAwaiter {
        TimerAwaiter(GPU &gpu, uint32_t deadline) : m_gpu(gpu), m_deadline(deadline) {}
        // The coroutine can be destroyed while it waits.
        ~TimerAwaiter() {
            if (m_timer) m_gpu.cancelTimer(m_timer);
        }
        constexpr bool await_ready() const { return false; }
        void await_suspend(std::coroutine_handle<> handle) {
            m_timer = m_gpu.armTimer(m_deadline, [this, handle](uint32_t) {
                m_timer = 0;
                handle.resume();
            });
        }
        void await_resume() {}
        GPU &m_gpu;
        uint32_t m_deadline;
        uintptr_t m_timer = 0;
    };

  public:
    /**
     * @brief The video mode and other settings, for `initialize`.
     */
    struct Configuration;

    /**
     * @brief The width of the picture, in pixels.
     */
    enum class Resolution { W256, W320, W368, W512, W640 };

    /**
     * @brief The video standard. `AUTO` picks it from the region letter of the
     * BIOS.
     */
    enum class VideoMode { AUTO, NTSC, PAL };

    /**
     * @brief The format of the pixels sent to the screen. The GPU only draws in
     * 15 bits.
     */
    enum class ColorMode { C15BITS, C24BITS };

    /**
     * @brief The number of lines of the picture: 240 progressive, 480
     * interlaced.
     *
     * @details Progressive modes draw into two buffers in turn, at lines 0 and
     * 256 of VRAM. Interlaced ones only have one buffer, at line 0.
     */
    enum class Interlace { PROGRESSIVE, INTERLACED };

    /**
     * @brief Whether `initialize` clears the whole VRAM.
     */
    enum class MiscSetting { CLEAR_VRAM, KEEP_VRAM };

    /**
     * @brief Sets the video mode, and starts what the rest of this class needs.
     *
     * @details To be called once, from `Application::prepare`. It starts root
     * counter 1, which the timers and `now` rely on, the vsync counter, and the
     * DMA channels, and turns the display on.
     *
     * @param config The settings. See `Configuration`.
     */
    void initialize(const Configuration &config);

    /**
     * @brief Changes the video mode after `initialize`.
     *
     * @details This blocks until the transfer in progress, if any, and the
     * drawing are finished. The GPU gets reset, but the contents of VRAM stay:
     * `MiscSetting::CLEAR_VRAM` is ignored, so clear what needs to be.
     *
     * Until the next frame flip, the screen shows the buffer at line 0. When
     * `getParity` is 0, this is also the one that is being drawn, so the
     * rest of the frame is drawn in plain sight.
     *
     * @param config The new settings.
     */
    void reinitialize(const Configuration &config);

    static constexpr uint32_t US_PER_HBLANK = 64;  ///< What the timers count for one scanline, in microseconds.

    /**
     * @brief The largest payload that goes out in a linked list DMA, in bytes.
     *
     * @details `chain` accepts larger fragments: the DMA interrupt handler
     * sends them as normal DMA transfers.
     */
    static constexpr unsigned c_chainThreshold = 56;

    /**
     * @brief Granularity of an oversized DMA chain fragment, in words.
     *
     * @details A DMA linked list node stores its payload size in 8 bits, so a plain node holds at
     * most 255 words. `chain` accepts larger fragments as "oversized packets", which the DMA
     * interrupt handler sends as a normal DMA transfer. Their payload must be a multiple of this
     * many words; pad the tail with GP0(00h) NOPs.
     */
    static constexpr unsigned c_oversizedGranularity = 16;
    /**
     * @brief Largest fragment `chain` accepts, in words.
     */
    static constexpr unsigned c_maxOversizedWords = 255 * c_oversizedGranularity;

    /**
     * @brief Returns the refresh rate of the GPU.
     *
     * @details This method will return either 60 or 50, depending on the current
     * video mode.
     */
    unsigned getRefreshRate() const { return m_refreshRate; }

    /**
     * @brief Returns the number of vsyncs until the last frame flip.
     *
     * @details This returns the internal frame counter being kept by the
     * GPU class. The 32 bits value will wrap around when it reaches 2^32
     * frames, which is 2 years, 3 months, 7 days, 6 hours, 6 minutes and
     * 28.27 seconds when running constantly at a 60Hz refresh rate. This
     * counter will be incremented during the frame flip operation by the
     * appropriate number of hardware frames which have passed since the
     * last frame flip. In other words, this counter monotonically increases
     * by one for each vsync event that occurred during the last rendering.
     */
    uint32_t getFrameCount() const { return m_previousFrameCount; }

    /**
     * @brief Returns the number of vsyncs since the GPU was initialized, as of now.
     *
     * @details Unlike `getFrameCount`, which is latched once per frame, this is
     * the live counter the vblank interrupt increments. Spinning until it changes
     * is how to wait for the start of the next vblank.
     */
    uint32_t getLiveFrameCount() const {
        eastl::atomic_signal_fence(eastl::memory_order_acquire);
        return *const_cast<const volatile uint32_t *>(&psyqoFrameCounter);
    }

    /**
     * @brief Get the index of the current drawing buffer.
     *
     * @details This method will return the index of the current drawing buffer,
     * while the other one is on screen. The index will be either 0 or 1, and will be updated during the frame
     * flip operation. This is useful for double buffering: when designing an
     * application which uses double buffering, the application should keep
     * two sets of data, one for each buffer. The application should
     * then use the `getParity` method to determine which if its two sets
     * of data should be used for the current frame.
     *
     * Interlaced modes only have one buffer, but the index still changes at
     * every flip.
     *
     * @return unsigned The index of the current drawing buffer, either 0 or 1.
     */
    unsigned getParity() const { return m_parity; }

    /**
     * @brief Immediately clears the drawing buffer.
     *
     * @details This method will immediately clear the drawing buffer
     * with the specified color.
     * @param bg The color to fill the drawing buffer with.
     */
    void clear(Color bg = {{0, 0, 0}});

    /**
     * @brief Sets a `FastFill` primitive to clear the current drawing buffer.
     *
     * @details This method will set the `FastFill` primitive passed as
     * an argument in a way to completely clear the current drawing buffer with
     * the specified color. This will be done in accordance to the current
     * drawing buffer settings.
     * @param ff The `FastFill` primitive to set.
     * @param bg The color to issue.
     */
    void getClear(Prim::FastFill &ff, Color bg = {{0, 0, 0}}) const;

    /**
     * @brief Sets a `FastFill` primitive to clear the next drawing buffer.
     *
     * @details This method will set the `FastFill` primitive passed as
     * an argument in a way to completely clear the next drawing buffer with
     * the specified color. This will be done in accordance to the next
     * drawing buffer settings, after a flip. This is useful for clearing the
     * buffer within a dma chain to be sent during the frame flip.
     * @param ff The `FastFill` primitive to set.
     * @param bg The color to issue.
     */
    void getNextClear(Prim::FastFill &ff, Color bg = {{0, 0, 0}}) const;

    /**
     * @brief Uploads a buffer to the VRAM as a blocking call.
     *
     * @details This method will immediately upload the specified set of
     * pixels to the VRAM, at the specified location and size. The GPU
     * cache will be flushed. It will block until completion of the upload.
     * Timers and callbacks run in the meantime.
     * @param data The pixels to upload. Must be a contiguous array of
     * 16-bpp pixels, with the number of pixels being equal to the area
     * specified by the `region` parameter. Must be 4 bytes aligned.
     * @param region The region in VRAM to upload the pixels to. The number of
     * pixels has to be even. An empty region does nothing. The bounds are not
     * checked.
     */
    void uploadToVRAM(const uint16_t *data, Rect region);

    /**
     * @brief Uploads a buffer to the VRAM as a non-blocking call.
     *
     * @details This method will initiate an upload of the specified set of
     * pixels to the VRAM, at the specified location and size. The GPU
     * cache will be flushed. It will return immediately, and the upload
     * will be performed in the background. Upon completion, the specified
     * callback will be called. If `dmaCallback` is set to `FROM_ISR`, the
     * callback will be called from the interrupt handler, and care must be
     * taken to properly synchronize variable changes. Please use the EASTL's
     * `atomic_signal_fence` function for this purpose. Such a callback may
     * capture two words at most, see `DMA::DmaCallback`. If `dmaCallback`
     * is set to `FROM_MAIN_LOOP`, the callback will be called in the same
     * execution context as the main loop, and it is therefore safe to access
     * variables there. The callback will thus be called between calls to the
     * current scene's `frame` method, or during `GPU::pumpCallbacks()`.
     * Note that during the upload, no GPU operation should be performed.
     * Starting a second transfer while the first one is running aborts.
     * @param data The pixels to upload. Must be a contiguous array of
     * 16-bpp pixels, with the number of pixels being equal to the area
     * specified by the `region` parameter. Must be 4 bytes aligned, and stay
     * valid until the callback is called.
     * @param region The region in VRAM to upload the pixels to. The number of
     * pixels has to be even. The bounds are not checked. With an empty region
     * there is no transfer, and with `FROM_ISR` the callback is then called
     * before this method returns, with interrupts disabled.
     * @param callback The callback to call upon completion.
     * @param dmaCallback `DMA::FROM_MAIN_LOOP` or `DMA::FROM_ISR`.
     */
    void uploadToVRAM(const uint16_t *data, Rect region, eastl::function<void()> &&callback,
                      DMA::DmaCallback dmaCallback = DMA::FROM_MAIN_LOOP);

    /**
     * @brief Downloads a part of the VRAM to a buffer as a blocking call.
     *
     * @details The GPU first completes everything it was sent before this
     * call. As with `uploadToVRAM`, there can't be another GPU transfer at the
     * same time, and that includes the chain which a frame flip starts: call
     * `waitChainIdle` first.
     * @param data Where to store the 16-bpp pixels, aligned to 4 bytes. The
     * pixels come in pairs: if the area of the region is an odd number, one
     * more is written, with an undefined value.
     * @param region The region in VRAM to download the pixels from. If it has
     * more than 131070 pixels, their number has to be a multiple of 16, as is
     * the case for any height with a width that is a multiple of 16.
     */
    void downloadFromVRAM(uint16_t *data, Rect region);

    /**
     * @brief Downloads a part of the VRAM to a buffer as a non-blocking call.
     *
     * @details The download is performed in the background. See the
     * non-blocking variant of `uploadToVRAM` for more information about
     * asynchronous transfers, and the blocking variant of this method for
     * more information about downloads.
     * @param data Where to store the pixels.
     * @param region The region in VRAM to download the pixels from.
     * @param callback The callback to call upon completion.
     * @param dmaCallback `DMA::FROM_MAIN_LOOP` or `DMA::FROM_ISR`.
     */
    void downloadFromVRAM(uint16_t *data, Rect region, eastl::function<void()> &&callback,
                          DMA::DmaCallback dmaCallback = DMA::FROM_MAIN_LOOP);

    /**
     * @brief Returns the region of the VRAM that is on display.
     *
     * @details The frame there is complete once the GPU is done with what the
     * last frame flip waited for, which `downloadFromVRAM` takes care of. The
     * size is in 16-bit VRAM units: with `ColorMode::C24BITS`, the width is one
     * and a half times the number of pixels.
     */
    Rect getDisplayRegion() const;

    /**
     * @brief Returns the color mode of the display.
     */
    ColorMode getColorMode() const { return m_24bits ? ColorMode::C24BITS : ColorMode::C15BITS; }

    /**
     * @brief Writes the picture on display to a host file through PCDRV.
     *
     * @details This is a screenshot, as an uncompressed BMP file, which any
     * image viewer opens. It can be called from `Scene::frame`: it waits for
     * the current chain and for the drawing to complete, so the picture is a
     * whole frame. In interlaced mode, which has a single buffer, one line out
     * of two is from the frame before. The call blocks until the file is
     * written, which takes about 14 seconds for 320x240 over a serial port at
     * 115200 bauds, with the interrupts off for most of that time. Timers and
     * callbacks still run in between, and can't start a GPU transfer. The
     * function needs a bit more than 4kB of stack.
     *
     * After `Kernel::takeOverKernel`, this needs `Monitor::install`.
     * @param path The name of the file.
     * @return False if the file could not be created or a write fell short.
     */
    bool dumpDisplayPCDRV(const char *path);

    /**
     * @brief Writes a part of the VRAM to a host file through PCDRV.
     *
     * @details This is the same as `dumpDisplayPCDRV`, for any region, and
     * always as 15-bit colors. The top bit of each pixel is in the file too.
     * @param path The name of the file.
     * @param region The region in VRAM to write, all of it by default.
     * @return False if the file could not be created or a write fell short.
     */
    bool dumpVRAMPCDRV(const char *path, Rect region = {{{{.x = 0, .y = 0}}}, {{{.x = 1024, .y = 512}}}});

    /**
     * @brief Immediately sends a fragment to the GPU. This is a blocking operation.
     * See the fragments.hh file for more information.
     *
     * @param fragment The fragment to send to the GPU.
     */
    template <Fragment Frag>
    void sendFragment(const Frag &fragment) {
        sendFragment(reinterpret_cast<const uint32_t *>(&fragment.head + 1), fragment.getActualFragmentSize());
    }

    /**
     * @brief Sends a fragment to the GPU as a non-blocking call.
     *
     * @details See the non-blocking variant of `uploadToVRAM` for more information about asynchronous transfers.
     * With `DMA::FROM_ISR`, the callback may capture two words at most.
     *
     * @param fragment The fragment to send to the GPU.
     * @param callback The callback to call upon completion.
     * @param dmaCallback `DMA::FROM_MAIN_LOOP` or `DMA::FROM_ISR`.
     */
    template <Fragment Frag>
    void sendFragment(const Frag &fragment, eastl::function<void()> &&callback,
                      DMA::DmaCallback dmaCallback = DMA::FROM_MAIN_LOOP) {
        sendFragment(reinterpret_cast<const uint32_t *>(&fragment.head + 1), fragment.getActualFragmentSize(),
                     eastl::move(callback), dmaCallback);
    }

    /**
     * @brief Immediately disables the scissoring of the VRAM.
     *
     * @details The drawing offset is also set to 0, so coordinates are those of
     * the whole VRAM until the next `enableScissor`, or the next frame flip.
     */
    void disableScissor();

    /**
     * @brief Enables the scissoring of the VRAM.
     *
     * @details This method will enable the scissoring of the VRAM,
     * and will clip the drawing to the currently active buffer. The drawing
     * offset is set to that buffer too. Every frame flip does this.
     */
    void enableScissor();

    /**
     * @brief Gets the current scissoring region.
     *
     * @details This method will set the scissor primitive to the currently
     * active drawing buffer.
     * @param scissor The scissor primitive to set.
     */
    void getScissor(Prim::Scissor &scissor);

    /**
     * @brief Gets the next scissoring region.
     *
     * @details This method will set the scissor primitive to the next
     * active drawing buffer. This is useful for setting the scissor
     * within a dma chain to be sent during the frame flip.
     * @param scissor The scissor primitive to set.
     */
    void getNextScissor(Prim::Scissor &scissor);

    /**
     * @brief Waits until the GPU is ready to receive a command.
     *
     * @details Timers and callbacks run in the meantime, except in a DMA callback called from the interrupt handler.
     */
    void waitReady();

    /**
     * @brief Waits until the GPU's FIFO is ready to receive data.
     *
     * @details Timers and callbacks run in the meantime, except in a DMA callback called from the interrupt handler.
     */
    void waitFifo();

    /**
     * @brief Sends a raw 32 bits value to the Data register of the GPU.
     *
     * @details This does not wait: see `waitReady` and `waitFifo`.
     *
     * @param data The value to send.
     */
    static void sendRaw(uint32_t data) { Hardware::GPU::Data = data; }

    /**
     * @brief Sends a primitive to the GPU. This is a blocking call.
     *
     * @details This method will immediately send the specified primitive to the GPU.
     * @param primitive The primitive to send to the GPU.
     */
    template <Primitive Prim>
    void sendPrimitive(const Prim &primitive) {
        waitReady();
        const uint32_t *ptr = reinterpret_cast<const uint32_t *>(&primitive);
        constexpr size_t size = sizeof(Prim) / sizeof(uint32_t);
        for (int i = 0; i < size; i++) {
            if constexpr (sizeof(Prim) > c_chainThreshold) waitFifo();
            sendRaw(*ptr++);
        }
    }

    /**
     * @brief Chains a fragment to the next DMA chain transfer.
     *
     * @details This method will chain a fragment to the next DMA chain transfer. DMA Chaining is a complex
     * operation, and it is recommended that you use the `sendFragment` method instead if you are unsure.
     * This can be used while a DMA chain is being sent. Use the `sendChain` method to transfer the DMA chain
     * during the current frame, or simply return from the current scene's `frame` method to transfer the
     * DMA chain automatically during the frame flip operation. Note that the latter means the DMA chain
     * will render on the _next_ rendered frame, thus creating a sort of triple buffering system. The
     * constructed DMA chain will thus need to be using the `Next` variants of the primitive constructors,
     * if applicable.
     * @param fragment The fragment to chain.
     */
    template <Fragment Frag>
    void chain(Frag &fragment) {
        chain(&fragment.head, &fragment.head, fragment.getActualFragmentSize());
    }

    /**
     * @brief Chains an already constructed DMA chain to the next DMA chain transfer.
     *
     * @details This method will chain an already constructed DMA chain to the next DMA chain transfer.
     * This is an even more complex operation than the previous `chain` method, as it requires the
     * user to construct the DMA chain manually. Some helpers are provided in the `Fragments` namespace.
     * @param first The pointer to the first fragment of the chain.
     * @param last The pointer to the last fragment of the chain.
     */
    template <Fragment Frag1, Fragment Frag2>
    void chain(Frag1 *first, Frag2 *last) {
        auto count = last->getActualFragmentSize();
        Kernel::assert(count <= (c_chainThreshold / 4), "Last element of the chain is too big");
        chain(&first->head, &last->head, last->getActualFragmentSize());
    }

    /**
     * @brief Chains an ordering table to the next DMA chain transfer.
     *
     * @details This method will chain an ordering table to the next DMA chain transfer. The ordering table
     * will be cleared automatically after the transfer is complete, before the callback of `sendChain` is called.
     * It can be filled again from then on. During the transfer, nothing may be inserted into it: with the transfer of
     * the frame flip, which overlaps the next frame, this takes one table per value of `getParity`.
     *
     * @param table The ordering table to chain.
     */
    template <size_t N, Safe safety = Safe::Yes>
    void chain(OrderingTable<N, safety> &table) {
        chain(&table.m_table[N].head, &table.m_table[0].head, 0);
        scheduleOTC(&table.m_table[N].head, N + 1);
    }

    /**
     * @brief Chains a runtime-sized ordering table to the next DMA chain transfer.
     *
     * @details Same as the `OrderingTable` overload above.
     * @param table The ordering table to chain.
     */
    template <Safe safety = Safe::Yes>
    void chain(DynamicOrderingTable<safety> &table) {
        size_t n = table.size();
        chain(&table.m_table[n].head, &table.m_table[0].head, 0);
        scheduleOTC(&table.m_table[n].head, n + 1);
    }

    /**
     * @brief Immediately sends the current DMA chain
     *
     * @details This method will immediately send the current DMA chain to the GPU, and block until completion.
     * Without anything chained, it does nothing. Timers and callbacks run in the meantime.
     */
    void sendChain();

    /**
     * @brief Initiates the transfer of the current DMA chain.
     *
     * @details See the non-blocking variant of `uploadToVRAM` for more information about asynchronous transfers.
     * Without anything chained, there is no transfer. The callback is called from the main loop as usual, or, for
     * `DMA::FROM_ISR`, before this method returns, with interrupts disabled. With `DMA::FROM_ISR`, the callback may
     * capture two words at most.
     * @param callback The callback to call upon completion.
     * @param dmaCallback `DMA::FROM_MAIN_LOOP` or `DMA::FROM_ISR`.
     */
    void sendChain(eastl::function<void()> &&callback, DMA::DmaCallback dmaCallback = DMA::FROM_MAIN_LOOP);

    /**
     * @brief Gets the status of the background DMA transfer operation when initiated by a frame flip.
     *
     * @return true if no background DMA transfer is in progress nor completed.
     */
    bool isChainIdle() const;

    /**
     * @brief Gets the status of the background DMA transfer operation when initiated by a frame flip.
     *
     * @return true if a background DMA transfer is in progress.
     */
    bool isChainTransferring() const;

    /**
     * @brief Gets the status of the background DMA transfer operation when initiated by a frame flip.
     *
     * @return true if a background DMA transfer has completed, and is now waiting for a frame flip.
     */
    bool isChainTransferred() const;

    /**
     * @brief Waits until the background DMA transfer operation initiated by a frame flip is complete.
     *
     */
    void waitChainIdle() {
        while (isChainTransferring()) pumpCallbacks();
    }

    /**
     * @brief Gets the current timestamp in microseconds.
     *
     * @details The current timestamp is in microseconds. It will wrap around after a bit more than
     * an hour, so it shouldn't be used for deadlines that are more than 30 minutes away. This relies
     * on root counter 1 set in hsync mode without any target value. The value will be updated
     * during the idle moments of the page flip, without relying on interrupts. The precision isn't
     * really good, as it assumes one scanline runs at 64us, but it should be good enough for most
     * purposes. An NTSC scanline is about 63.6us, so in the NTSC video modes this clock is about 0.7% too
     * fast, or 1 second every 2 minutes and a half. Its monotonicity should be proper however.
     *
     * The method `now()` should be reserved for interacting with timers. If longer span is required,
     * with more accuracy but less precision, for something that's not related with timers, then the
     * current amount of time in seconds since the application started can simply be obtained using
     * `getFrameCount() / getRefreshRate()`.
     * @return The current timestamp in microseconds.
     */
    uint32_t now() const { return m_currentTime; }

    /**
     * @brief Creates a single-use timer.
     *
     * @details This method will create a single-use timer. The timer will fire after the specified
     * deadline has passed. Timers will only fire during the idle period of the CPU, for example
     * during calls to `sendFragment`, or between calls to the `frame` method of the current scene.
     * If the scene takes too long to compute, timers may significantly be delayed past their set
     * deadline. The deadline can be computed based on the return value of the `now()` method. It
     * is okay if the deadline rolls over their 32 bits span. Simply doing
     * `gpu().now() + DELAY_IN_MICROSECONDS` will still work, as long as the delay isn't greater
     * than 30 minutes. A timer which the callback of another timer arms for the current time fires in
     * the next `pumpCallbacks`. One whose deadline has already passed fires in the same one, so a
     * callback that arms the next timer at its own deadline plus a period makes up for late frames.
     * Single-use timers will automatically be disabled upon being fired, and their id will no longer
     * be valid. The returned id is guaranteed to be unique across active timers, but may collide
     * with the id of timers that got canceled or got disabled on their own.
     * @param deadline The deadline of the timer in microseconds.
     * @param callback The callback function to be called when the timer expires. Its argument is the
     * current time, as `now()` returns it.
     * @return The id of the created timer.
     */
    uintptr_t armTimer(uint32_t deadline, eastl::function<void(uint32_t)> &&callback);

    /**
     * @brief Delays the coroutine for a specified amount of time.
     *
     * @details This method will delay the coroutine for a specified amount of time. This
     * is a coroutine-friendly version of the `armTimer` method. The coroutine will be
     * suspended until the delay has passed. The delay is specified in microseconds, and
     * the timer literals can be used to specify the delay. The function can only be called
     * from within a coroutine, and is meant to be used with the `co_await` keyword.
     * Destroying the coroutine while it waits cancels the timer.
     * @param microseconds The amount of time to delay the coroutine in microseconds.
     * @return TimerAwaiter The awaitable object to be used with the `co_await` keyword.
     */
    TimerAwaiter delay(uint32_t microseconds) { return {*this, now() + microseconds}; }

    /**
     * @brief Creates a periodic timer.
     *
     * @details This method will create a periodic timer. The timer will fire every `period` microseconds.
     * See the `armTimer` method for more information about timers in general. Periodic timers
     * will first fire at `now() + period` microseconds, and then every `period` microseconds thereafter.
     * They will never be canceled automatically.
     * @param period The period of the timer in microseconds.
     * @param callback The callback function to be called when the timer expires. Its argument is the
     * current time, as `now()` returns it.
     * @return The id of the created timer.
     */
    uintptr_t armPeriodicTimer(uint32_t period, eastl::function<void(uint32_t)> &&callback);

    /**
     * @brief Changes the period of a periodic timer.
     *
     * @details This method will change the period of a periodic timer. The timer now will fire
     * every `period` microseconds instead of its previous period. When the `reset` argument is
     * false, the next deadline for the timer will be adjusted according to the difference
     * between the new period and the previous one. If the new period is shorter, and the
     * deadline goes in the past, the timer will fire as soon as possible. When the `reset`
     * argument is true, the new deadline will be set to `now() + period`.
     * This method has no effect if the timer is not periodic.
     * @param id The id of the timer to change.
     * @param period The new period of the timer, in microseconds.
     * @param reset Whether to count the new period from now, instead of adjusting the deadline.
     */
    void changeTimerPeriod(uintptr_t id, uint32_t period, bool reset = false);

    /**
     * @brief Pauses a timer.
     *
     * @details This method will pause a timer. It will not fire anymore, even if its deadline
     * had already passed at the moment of this call, but it will remain active, and its id
     * will remain valid. The remainder of the deadline will be remembered, for when the timer
     * is resumed. This method has no effect if the timer is already paused.
     * @param id The id of the timer to pause.
     */
    void pauseTimer(uintptr_t id);

    /**
     * @brief Resumes a paused timer.
     *
     * @details This method will resume a paused timer. The timer will be able to fire again,
     * according to its original settings. The new deadline will be calculated from the
     * remainder of the time left when it was paused. This method will have no effect if the
     * timer is not paused.
     * @param id The id of the timer to resume.
     */
    void resumeTimer(uintptr_t id);

    /**
     * @brief Cancels a timer.
     *
     * @details This method will cancel an active timer. The timer will no longer fire.
     * Its id will no longer be valid.
     * @param id The id of the timer to cancel.
     */
    void cancelTimer(uintptr_t id);

    /**
     * @brief Runs one round of event processing.
     *
     * @details While this method is technically for internal use, it is exposed here
     * for convenience. It will run one round of event processing, including the
     * processing of timers. This method should be called in a loop when waiting
     * for other events to be processed.
     */
    void pumpCallbacks();

  private:
    // An oversized node's header stores size >> c_oversizedShift, and bit 0 of the link pointing at
    // it flags it. That link also carries bit 23, so the DMA engine stops there and never reads the
    // node; the engine ignores the low two bits of a link while MADR keeps them, so the interrupt
    // handler sees the flag. tests/dma/dma/dma.c covers that in linked_dma_800001_terminator and
    // linked_dma_odd_terminator.
    static constexpr unsigned c_oversizedShift = 4;
    static constexpr unsigned c_maxNodeWords = 255;
    static_assert((1u << c_oversizedShift) == c_oversizedGranularity);
    GPU();
    GPU(const GPU &) = delete;
    GPU(GPU &&) = delete;
    GPU &operator=(const GPU &) = delete;
    GPU &operator=(GPU &&) = delete;
    void sendFragment(const uint32_t *data, size_t count);
    void sendFragment(const uint32_t *data, size_t count, eastl::function<void()> &&callback,
                      DMA::DmaCallback dmaCallback);
    bool dumpPCDRV(const char *path, Rect region, bool as24bits);
    void scheduleNormalDMA(uintptr_t data, size_t count);
    void scheduleChainedDMA(uintptr_t head);
    void chain(uintptr_t *first, uintptr_t *last, size_t count);
    void scheduleOTC(uintptr_t *start, uint32_t count);
    void checkOTCAndTriggerCallback();
    void applyConfiguration(const Configuration &config);
    uintptr_t numberTimer();
    void pumpWhileWaiting();
    void prepareForTakeover();

    eastl::function<void(void)> m_dmaCallback = nullptr;
    unsigned m_refreshRate = 0;
    int m_width = 0;
    int m_height = 0;
    uint32_t m_currentTime = 0;
    uint32_t m_previousFrameCount = 0;
    // Value of psyqoFrameCounter during the last 480i field GPUSTAT.31 was seen set in.
    uint32_t m_lastLongFieldFrame = 0x80000000;
    unsigned m_parity = 0;
    uintptr_t *m_chainHead = nullptr;
    uintptr_t *m_chainTail = nullptr;
    size_t m_chainTailCount = 0;
    enum { CHAIN_IDLE, CHAIN_TRANSFERRING, CHAIN_TRANSFERRED } m_chainStatus = CHAIN_IDLE;
    struct Timer {
        eastl::function<void(uint32_t)> callback;
        uint32_t deadline;
        uint32_t period;
        int32_t pausedRemaining;
        bool periodic;
        bool paused = false;
        // Set by cancelTimer() instead of erasing while the callback is running.
        bool cancelled = false;
        // How many calls to the callback of a periodic timer are under way.
        uint8_t running = 0;
        // Counts the timers in the order they were armed.
        uint32_t serial = 0;
    };
    // New timers go to the end.
    eastl::fixed_list<Timer, 32> m_timers;
    uint32_t m_nextTimerSerial = 0;
    struct ScheduledOTC {
        uintptr_t *start;
        uint32_t count;
    };
    // The tables of the chain being built, and of the one being sent. Each sendChain() swaps them.
    eastl::fixed_list<ScheduledOTC, 32> m_OTCs[2];
    unsigned m_OTCsIndex = 0;
    uintptr_t *m_chainNext = nullptr;

    uint16_t m_lastHSyncCounter = 0;
    bool m_interlaced = false;
    bool m_24bits = false;
    int16_t m_displayY = 0;
    bool m_fromISR = false;
    bool m_flushCacheAfterDMA = false;
    // Whether the node m_chainNext points at is an oversized packet. The flag lives in bit 0 of the
    // link that points at it, so it has to be carried across the state machine rather than re-read.
    bool m_chainNextOversized = false;
    bool m_chainHeadOversized = false;

    void flip();
    friend class Application;
    friend void psyqo::Kernel::takeOverKernel();
};

}  // namespace psyqo

#include "psyqo/internal/gpu/configuration.hh"
