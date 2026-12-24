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
#include <EASTL/string_view.h>
#include <stdint.h>

#include "psyqo/cdrom-device.hh"
#include "psyqo/gpu.hh"
#include "psyqo/iso9660-parser.hh"

namespace psyqo::paths {

class ArchiveManager;

/**
 * @brief Streams an STR movie off the CD-ROM: MDEC video and interleaved XA audio.
 *
 * @details The player only knows about a run of sectors: a start LBA and a sector
 * count. Where they come from is the business of the helpers at the bottom of this
 * file, which resolve an ISO9660 path or an archive entry into that pair.
 *
 * The sectors are read in one continuous ReadS, at double speed unless a movie made
 * for single speed asks otherwise (Options::doubleSpeed). Video sectors
 * (the 0x0160 chunk magic at the start of their user data) are reassembled into
 * frame slots straight from the CD-ROM interrupt, and XA-ADPCM audio sectors go to
 * the SPU through the drive, without ever touching RAM. Frames are VLC-decoded
 * with bsdec, run through the MDEC one 16-pixel column at a time, and each column
 * is uploaded to VRAM while the next one decodes.
 *
 * The player draws into psyqo's own double buffer, and presents through the
 * normal `frame()` / flip cycle: call `frame()` from the scene's `frame()`, and it
 * returns once the back buffer holds the next movie frame, so the flip that
 * follows shows it. That means a scene playing a movie does nothing else while it
 * plays, which is what the original libraries did too.
 *
 * The GPU has to be configured by the application for the depth the player
 * outputs: 24 bits per pixel by default, 15 bits with `Options::rgb24 = false`.
 * In 24 bits, a 320 pixels wide frame occupies 480 halfwords of VRAM per buffer.
 *
 * With `Options::vramX` set, frames go to that one VRAM rectangle instead, always
 * in 15 bits, for a program that draws the movie as a texture: `frame()` then
 * returns once the rectangle holds the next frame, and the display is left alone.
 *
 * The CD-ROM device is owned by the player for the duration of the playback.
 */
class StrPlayer {
  public:
    /**
     * @brief When a decoded frame gets shown.
     */
    enum class Present : uint8_t {
        /**
         * @brief Show a decoded frame at the first vblank after the NEXT frame
         * has arrived off the disc, the way Sony's libraries do.
         *
         * @details The disc sets the rate, and the vblank wait keeps the swap
         * out of the visible picture. A 320x240 24-bit frame takes about 480
         * scanlines to decode, so a 30 fps movie holds 30 fps at 60 Hz but is
         * shown at 25 fps at 50 Hz, dropping one frame in six.
         */
        STREAM,
        /**
         * @brief Switch the display to a frame the moment it is decoded,
         * wherever the beam is.
         *
         * @details Keeps 30 fps at 50 Hz, but the swap lands anywhere in the
         * picture and tears visibly on fast motion.
         */
        ASAP,
    };

    /**
     * @brief The settings of a playback.
     */
    struct Options {
        bool rgb24 = true;  ///< Output 24 bits per pixel instead of 15. The GPU has to be configured for the same.
        bool audio = true;  ///< Play the XA audio.
        /**
         * @brief Off for a movie encoded for single speed.
         */
        bool doubleSpeed = true;
        /**
         * @brief Setfilter: only play the XA channel matching `xaFile` and
         * `xaChannel`.
         *
         * @details When false, the drive plays every audio sector it meets.
         */
        bool xaFilter = false;
        uint8_t xaFile = 0;
        uint8_t xaChannel = 0;
        Present present = Present::STREAM;  ///< When a decoded frame gets shown.
        /**
         * @brief Number of frames the reassembly ring holds, at least 2.
         */
        uint8_t frameSlots = 3;

        /**
         * @brief The sector budget of a single frame, 1 to 32.
         *
         * @details A frame using more chunks than this is dropped.
         */
        uint8_t maxSectorsPerFrame = 12;
        /**
         * @brief Run-level buffer for bsdec, in halfwords; two are allocated.
         *
         * @details A frame needing more is dropped. Retail 320x240 movies need
         * up to 26304 (Suikoden II) and 25600 (Castlevania SOTN).
         */
        uint32_t rlHalfwords = 28672;
        /**
         * @brief Width of the display the frame is centered in, in pixels.
         */
        uint16_t displayWidth = 320;
        uint16_t displayHeight = 240;  ///< Its height, in lines.
        /**
         * @brief Where in VRAM to decode, for a frame drawn as a texture, or -1
         * for the back buffer.
         *
         * @details The pixels are always 15-bit then (`rgb24` is ignored). This
         * is one rectangle, not double buffered: each frame lands in it during
         * `frame()`, so a caller that draws from it waits for its own chain to
         * finish before calling `frame()`.
         */
        int16_t vramX = -1;
        int16_t vramY = 0;  ///< The line, when `vramX` is set.
    };

    /**
     * @brief The state of the playback. See `frame`.
     */
    enum class Status : uint8_t { IDLE, PLAYING, ENDED, FAILED };

    /**
     * @brief What happened since the last call to `play`.
     */
    struct Stats {
        uint32_t framesShown = 0;     ///< frames presented
        uint32_t framesDropped = 0;   ///< lost in reassembly: missing chunks, or no free slot
        uint32_t dropIncomplete = 0;  ///< of which a new frame started before every chunk arrived
        uint32_t dropRingFull = 0;    ///< of which the decoder was behind and no slot was free
        uint32_t framesRejected = 0;  ///< complete, but bsdec or the MDEC refused them
        uint32_t videoSectors = 0;
        uint32_t otherSectors = 0;
        uint32_t readErrors = 0;
        uint32_t badAddresses = 0;
        uint32_t lastFrameNumber = 0;
        /**
         * @brief Vsyncs between two consecutive presented frames, 1, 2, 3, and
         * 4 or more.
         */
        uint32_t vsyncHistogram[4] = {};
        /**
         * @brief Scanline the display switch happened on, counted from the
         * start of vblank, in buckets of 32 lines. Only filled in
         * `Present::ASAP`.
         */
        uint32_t switchLineHistogram[10] = {};
        /**
         * @brief Scanlines from the start of a decode to its last column
         * landing in VRAM, in buckets of 64 lines, the last one 704 and up.
         */
        uint32_t decodeLineHistogram[12] = {};
    };

    /**
     * @brief Creates a player. Nothing is allocated until `play`.
     *
     * @param cdrom The CD-ROM device, which has to be prepared and reset.
     * @param gpu The GPU object.
     */
    StrPlayer(CDRomDevice &cdrom, GPU &gpu) : m_cdrom(cdrom), m_gpu(gpu) {}
    ~StrPlayer();

    /**
     * @brief Starts playing the movie in sectors [lba, lba + sectors).
     *
     * @details The CD-ROM device must be idle. Returns false if the buffers
     * could not be allocated. Playback actually happens in `frame()`.
     *
     * @param lba The first sector of the movie.
     * @param sectors The number of sectors.
     * @param options The settings. The other overload uses the defaults.
     * @return Whether the playback started.
     */
    bool play(uint32_t lba, uint32_t sectors, const Options &options);
    bool play(uint32_t lba, uint32_t sectors);

    /**
     * @brief The heap `play()` takes with these options, in bytes.
     *
     * @details It is one contiguous block, the allocator's header included, held
     * until the movie ends, fails, or is stopped. 0xffffffff when rlHalfwords
     * is over 4M (8 MiB of run-level buffer), which play() refuses.
     */
    static uint32_t heapNeeded(const Options &options);

    /**
     * @brief Drives the playback, to be called from the scene's `frame()`.
     *
     * @details Blocks until the back buffer holds the next frame to present, then
     * returns PLAYING. Returns ENDED once the stream is exhausted and every frame
     * was shown, FAILED if the drive gave up, and IDLE when not playing.
     *
     * The drive gave up when it went three seconds without a sector or an answer,
     * or when a read error came back after three retries, and more than 150
     * sectors, one second at double speed, were left after the last video sector.
     * With fewer left, that is the end of the movie, unless not a single sector
     * came in: that is FAILED at any length. The count of retries starts
     * over once 150 sectors were read without an error. The player does not see
     * the XA audio sectors the drive plays, so a movie which ends in more than 150
     * of them can end as FAILED.
     *
     * A drive that does not even answer the pause command gets another three
     * seconds, and is FAILED wherever the movie was. The player then cancels what it
     * asked, so the device is idle, but the drive may still answer: call the `reset()`
     * of the device before anything else is asked of it, another `play()` included.
     * After any other end that is not needed, and does no harm.
     */
    Status frame();

    /**
     * @brief Stops the playback early. The drive is paused and the buffers freed.
     *
     * @details This takes as long as the drive needs to get to the movie, when it
     * is not there yet. It gives up on a drive that does not answer the way
     * `frame()` does.
     * Call it from the main loop, between two calls to `frame()`, never
     * from a callback: it pumps callbacks itself while it waits for the drive.
     */
    void stop();

    /**
     * @brief What happened since the last call to `play`.
     */
    const Stats &stats() const { return m_stats; }

  private:
    struct Slot {
        uint8_t *data;
        uint32_t frameNumber;
        uint32_t size;
        uint32_t received;  // bitmask of chunks
        uint16_t chunks;
        uint16_t width;
        uint16_t height;
        uint8_t state;
    };
    friend class StrStreamAction;
    uint8_t *sectorDest(const uint8_t *header, uint32_t lba);
    void sectorLanded();
    void cdDone(bool success);
    void present();
    void checkStall();
    // More than a second of movie was left when the sectors stopped coming, or all of it.
    bool cutShort() const { return m_lastLba + 1 + 150 < m_end || m_lastLba + 1 == m_lba; }
    void requestStop(bool wait);
    bool vlcNext();
    void startDecode();
    void pump();
    void mdecOutIRQ();
    bool finishDecode();
    void abortDecode();
    void mdecReset();
    void finish();
    uint32_t hsyncs();
    void waitVBlankEdge();

    CDRomDevice &m_cdrom;
    GPU &m_gpu;
    Options m_options;
    Stats m_stats;
    struct Layout {
        uint32_t slotBytes, rlBytes, sliceBytes;
        uint32_t slotData, rl, slices, total;
        bool fits;  // false when rlHalfwords is past any PS1 RAM
        static Layout of(const Options &options);
    };
    uint8_t *m_heap = nullptr;
    Slot *m_slots = nullptr;
    struct Rl {
        uint32_t command;
        uint32_t halfwords;
        uint16_t width;
        uint16_t height;
    };
    uint16_t *m_rlBufs[2] = {nullptr, nullptr};
    Rl m_rlMeta[2] = {};
    unsigned m_rlIdx = 0;
    unsigned m_vlcIdx = 0;
    unsigned m_dmaSlot = ~0u;
    uint32_t m_colWords = 0;
    uint32_t m_decodeStart = 0;
    uint32_t m_decodeStartLine = 0;
    uint16_t m_colHeight = 0;
    int16_t m_colHw = 0;
    int16_t m_x0 = 0;
    int16_t m_y0 = 0;
    uint8_t m_colCount = 0;
    uint8_t m_colArmed = 0;
    uint8_t m_colDone = 0;
    uint8_t m_upStarted = 0;
    uint8_t m_upDone = 0;
    bool m_uploading = false;
    bool m_dma1Busy = false;
    bool m_decodeDone = false;
    bool m_decoding = false;
    bool m_decodeOk = false;
    uint16_t *m_slices[2] = {nullptr, nullptr};
    uint32_t m_lba = 0;
    uint32_t m_end = 0;
    uint32_t m_lastLba = 0;
    unsigned m_writeSlot = 0;
    unsigned m_readSlot = 0;
    int m_filling = -1;
    uint32_t m_skipFrame = 0xffffffff;
    bool m_haveRl = false;
    bool m_haveDecoded = false;
    bool m_needReset = false;
    bool m_failed = false;
    bool m_cdRunning = false;
    uint32_t m_lastSectorFrame = 0;
    uint32_t m_lastPresentVsync = 0;
    uint32_t m_hsyncHigh = 0;
    uint16_t m_hsyncLast = 0;
    uint32_t m_vblankRef = 0;
    uint32_t m_landing = 0;
    uint16_t m_savedSpuCtrl = 0;
    uint16_t m_savedCdLeft = 0;
    uint16_t m_savedCdRight = 0;
    uint32_t m_retryLba = 0;
    uint8_t m_retries = 0;
    bool m_pauseForced = false;
    bool m_stopping = false;
    Status m_status = Status::IDLE;
};

/**
 * @brief Resolves an ISO9660 path into the sector run of a movie.
 *
 * @details The callback receives the start LBA and the sector count, or false if
 * the path does not exist, is not a file, or could not be read.
 *
 * @param parser The parser, which has to be initialized.
 * @param path The path of the movie, as for `ISO9660Parser::getDirentry`. It is
 * not copied, so it has to stay valid until the callback is called.
 * @param callback The callback to call with the result.
 */
void resolveMovie(ISO9660Parser &parser, eastl::string_view path,
                  eastl::function<void(bool success, uint32_t lba, uint32_t sectors)> &&callback);

/**
 * @brief Resolves an archive entry into the sector run of a movie.
 *
 * @details The entry must use the STREAM method: raw sectors, stored as-is, whose
 * count is held in the entry's first 32-bit field. Returns false otherwise.
 *
 * @param archive The archive, which has to be initialized.
 * @param path The path of the movie in the archive.
 * @param lba Receives the start LBA.
 * @param sectors Receives the sector count.
 * @return Whether the entry was found and uses the STREAM method.
 */
bool resolveMovie(const ArchiveManager &archive, eastl::string_view path, uint32_t *lba, uint32_t *sectors);

}  // namespace psyqo::paths
