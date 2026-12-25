/*

MIT License

Copyright (c) 2024 PCSX-Redux authors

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

#include "psyqo/fixed-point.hh"
#include "psyqo/kernel.hh"

namespace psyqo {

/**
 * @brief The sound processor: uploads samples, and plays them.
 *
 * @details The SPU has 24 channels, also called voices, which play ADPCM
 * samples from its own 512kB of sound RAM. Most methods are static. An object
 * is only needed for the asynchronous uploads.
 */
class SPU {
  public:
    /**
     * @brief The size of the SPU's sound RAM, in bytes.
     *
     * @details Voice start and repeat addresses are stored as `address / 8` in
     * a 16 bit register, which covers exactly this range and not one byte more.
     */
    static constexpr uint32_t SOUND_RAM_SIZE = 512 * 1024;

    /**
     * @brief The size of a single ADPCM block, in bytes.
     *
     * @details An ADPCM block is a two byte header followed by 28 samples
     * stored as 4 bit nibbles. `dmaWrite` only takes a whole number of
     * blocks. The addresses the SPU itself uses are in units of 8 bytes.
     */
    static constexpr size_t ADPCM_BLOCK_SIZE = 16;

    /**
     * @brief The largest DMA block size the SPU will accept, in bytes.
     *
     * @details The block size field of `BCR` counts words, and the SPU's fifo
     * tops out at 16 of them.
     */
    static constexpr size_t MAX_DMA_BLOCK_SIZE = 16 * sizeof(uint32_t);

    /**
     * @brief Resets the SPU to a known, silent state.
     *
     * @details The kernel calls this during application startup, so there is
     * normally no reason to call it again. No voice plays after it, but the CD
     * audio input is on, at full volume: what the drive plays, CDDA or XA, is
     * heard without further ado. To change that, write to `SPU_VOL_CD_LEFT`,
     * `SPU_VOL_CD_RIGHT` and bit 0 of `SPU_CTRL`.
     */
    static void initialize();

    /**
     * @brief Enables asynchronous DMA transfers for this SPU object.
     *
     * @details Registers the SPU's DMA completion handler and arms the
     * corresponding interrupt, which is what lets the callback taking overload
     * of `dmaWrite` ever complete. Call it once, during application start:
     * a second call aborts.
     */
    void initAsync();

    /**
     * @brief Silences the given channels.
     *
     * @details Sets their volume to 0, and starts a silent sample on them. This
     * waits when one of them was started less than 6 scanlines earlier.
     *
     * @param channelMask A bitmask of the channels to silence.
     */
    static void silenceChannels(uint32_t channelMask);

    /**
     * @brief Synchronously uploads data to the SPU's sound RAM.
     *
     * @details Blocks until the transfer completes. All sizes are in bytes. This
     * aborts the program while another transfer is under way, such as one of the
     * asynchronous overload: wait for its callback.
     *
     * @param spuAddress The destination address in sound RAM. Must be 8 byte
     * aligned, and the transfer has to fit within `SOUND_RAM_SIZE`.
     * @param ramAddress The source address in main RAM. Must be 4 byte aligned.
     * @param dataSize The number of bytes to transfer. Must be a non-zero
     * multiple of `ADPCM_BLOCK_SIZE`.
     * @param blockSize The DMA block size in bytes, or 0 to pick the largest
     * one dividing `dataSize`. Must be a multiple of 4, no larger than
     * `MAX_DMA_BLOCK_SIZE`, and divide `dataSize` into at most 65535 blocks:
     * 4 and 8 are too small for a transfer of the whole sound RAM.
     */
    static void dmaWrite(uint32_t spuAddress, const void* ramAddress, size_t dataSize, size_t blockSize = 0);

    /**
     * @brief Asynchronously uploads data to the SPU's sound RAM.
     *
     * @details Returns as soon as the transfer has started, and requires
     * `initAsync` to have been called. Only one transfer may be in flight at a
     * time, but `callback` is free to start the next one.
     *
     * @param spuAddress The destination address in sound RAM. Must be 8 byte
     * aligned, and the transfer has to fit within `SOUND_RAM_SIZE`.
     * @param ramAddress The source address in main RAM. Must be 4 byte aligned,
     * and has to stay alive until the callback fires.
     * @param dataSize The number of bytes to transfer. Must be a non-zero
     * multiple of `ADPCM_BLOCK_SIZE`.
     * @param callback The function to call once the transfer has completed.
     * @param dmaCallback Whether to call it from the interrupt handler, or from
     * the main loop. From the interrupt handler, it may capture two words at
     * most, see `DMA::DmaCallback`.
     */
    void dmaWrite(uint32_t spuAddress, const void* ramAddress, size_t dataSize, eastl::function<void()>&& callback,
                  DMA::DmaCallback dmaCallback = DMA::FROM_MAIN_LOOP);

    /**
     * @brief How to play a sample.
     */
    struct ChannelPlaybackConfig {
        FixedPoint<12, uint16_t> sampleRate;  ///< The playback rate, 1.0 being 44100Hz.

        /**
         * @brief The volumes, as the voice volume registers hold them: 0 to
         * 0x3fff.
         */
        uint16_t volumeLeft, volumeRight;

        /**
         * @brief The envelope: the lower ADSR register in the low half, the
         * upper one in the high half.
         */
        uint32_t adsr;
    };

    /**
     * @brief Starts playing an ADPCM sample on the given channel.
     *
     * @param channelId The channel to play on, 0 to 23.
     * @param spuRamAddress The address of the sample in sound RAM. Must be 8
     * byte aligned and within `SOUND_RAM_SIZE`.
     * @param config The volume, sample rate and ADSR settings to use.
     * @param hardCut Whether to key the channel off before keying it back on.
     *
     * @details Any number of channels can be started in a row. A channel that
     * was started less than 2 scanlines earlier can start over when the next
     * one is started. Starting the same channel again within 6 scanlines waits
     * until they have passed. Call it from the main loop or from interrupt
     * handlers, not from both.
     */
    static void playADPCM(uint8_t channelId, uint32_t spuRamAddress, const ChannelPlaybackConfig& config, bool hardCut);

    /**
     * @brief Finds a channel that isn't playing anything.
     *
     * @details A channel counts as busy once `playADPCM` has started it, and is
     * free again when its envelope is at 0. Slow attacks are the exception: one
     * that takes more than 6 scanlines to leave 0 looks free until it does.
     *
     * @return The channel, or `NO_FREE_CHANNEL`.
     */
    static uint32_t getNextFreeChannel();

    static constexpr uint32_t NO_FREE_CHANNEL = 0xffffffff;  ///< What `getNextFreeChannel` returns when all are busy.
    static constexpr uint32_t BASE_SAMPLE_RATE = 44100;      ///< The sample rate of the SPU, in Hz.

    /**
     * @brief The first address in sound RAM that a program can use, in bytes.
     *
     * @details Below it are the capture buffers of the SPU, 4kB, and the silent
     * sample that `initialize` uploads.
     */
    static constexpr uint16_t BASE_ALLOC_ADDR = 0x1010;

  private:
    eastl::function<void()> m_dmaCallback = nullptr;
    unsigned m_dmaEventSlot = 0;
    bool m_transferPending = false;
    bool m_fromISR = false;
    bool m_initialized = false;
};

}  // namespace psyqo
