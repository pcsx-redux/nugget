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

#include "players/spdplayer/spdplayer.h"

#include <stddef.h>
#include <stdint.h>

#include "common/hardware/dma.h"
#include "common/hardware/spu.h"
#include "common/hardware/spuinit.h"
#include "common/hardware/spuupload.h"

// SPUDUMP magic: "PSXSPUDUMP v1r1\0\0"
static const uint8_t s_magic[16] = {
    'P', 'S', 'X', 'S', 'P', 'U', 'D', 'U',
    'M', 'P', 'v', '1', 'r', '1', '\0', '\0',
};

// Packet types
#define PKT_REG_WRITE    0x00
#define PKT_WAIT         0x01
#define PKT_END_PATTERN  0x02
#define PKT_LOOP_POINT   0x03
#define PKT_TRACE_BEGIN  0x04
#define PKT_ORDER_TABLE  0x10
#define PKT_PATTERN_HDR  0x11
#define PKT_SUBSONG_TBL  0x12
#define PKT_MACRO_DEF    0x13
#define PKT_SAMPLE_DIR   0x20
#define PKT_SAMPLE_DATA  0x21
#define PKT_TICK_RATE    0x30
#define PKT_TITLE        0x40
#define PKT_AUTHOR       0x41
#define PKT_GAME_ID      0x42
#define PKT_COMMENT      0x43
#define PKT_SUBSONG_NAME 0x44
#define PKT_VOICE_COUNT  0x45

#define MAX_ORDERS   256
#define MAX_PATTERNS 256
#define MAX_SAMPLES  128
#define MAX_MACROS   256
#define MAX_MACRO_WRITES 8

struct SPDSampleInfo {
    uint16_t spuAddr;   // in 8-byte units
    uint16_t length;    // in 8-byte units
    uint16_t loopAddr;  // in 8-byte units
    uint16_t flags;     // bit 0: has loop
};

// Public state
unsigned SPD_VoiceCount = 24;
unsigned SPD_OrderCount = 0;
unsigned SPD_CurrentOrder = 0;
unsigned SPD_PatternCount = 0;
unsigned SPD_SampleCount = 0;
unsigned SPD_SubsongCount = 0;
uint32_t SPD_hblanks = 0;
uint32_t SPD_hblanksFP = 0;
int SPD_ChangeOrderNextTick = 0;
unsigned SPD_NextOrder = 0;

// Private state
static const uint8_t* s_fileBase = NULL;
static uint32_t s_fileSize = 0;
static const uint32_t* s_stream = NULL;
static const uint32_t* s_loopPoint = NULL;
// Where a file without an order table, played as one flat stream, ends. Patterns have an end packet.
#define NO_STREAM_END ((const uint32_t*)0xffffffff)
static const uint32_t* s_streamEnd = NO_STREAM_END;
static uint32_t s_waitRemaining = 0;
// Words of a register write packet left after an inline wait, applied once the wait is over
static const uint32_t* s_regTail = NULL;
static uint32_t s_regTailCount = 0;
static uint32_t s_masterVolume = 0x3800;  // SPU main volume, reapplied on every SPUInit

// Order table: each entry is a pattern index
static uint16_t s_orderTable[MAX_ORDERS];
static uint32_t s_orderFlags = 0;
static uint32_t s_orderLoopTarget = 0;

// Number of order table packets in the file, and the subsong table mapping subsongs to them
static unsigned s_orderTableCount = 0;
static const uint32_t* s_subsongTable = NULL;

// Pattern table: each entry is a byte offset from file start
static uint32_t s_patternOffsets[MAX_PATTERNS];

// Sample directory for SFX playback
static struct SPDSampleInfo s_samples[MAX_SAMPLES];

// Macro system: stored sequences of voice-0-relative register writes
struct SPDMacroWrite {
    uint16_t offset;  // voice-0-relative register offset
    uint16_t value;
};

struct SPDMacro {
    struct SPDMacroWrite writes[MAX_MACRO_WRITES];
    uint8_t writeCount;
};

static struct SPDMacro s_macros[MAX_MACROS];
static unsigned s_macroCount = 0;

// Tick rate in 16.16 fixed-point Hz
static uint32_t s_tickRateFP = 50 << 16;  // default 50 Hz
// Payload of the tick rate packet the song starts at, or NULL
static const uint32_t* s_startRate = NULL;

// Reapplies the current master volume so it survives load/silence cycles (SPUInit is called
// by both loadInternal() and SPD_Silence()); SPD_SetMasterVolume persists through these.
static void SPUInit() { spuInit(s_masterVolume); }

static void SPUUpload(uint32_t spuAddr, const uint8_t* data, uint32_t size) { spuUploadRAM(spuAddr, data, size); }

static void SPUUnMute() { SPU_CTRL = 0xc000 | spuCDAudio(); }

static void SPUWaitIdle() {
    do {
        for (unsigned c = 0; c < 2045; c++) __asm__ volatile("");
    } while ((SPU_STATUS & 0x07ff) != 0);
}

static void updateHblanks() {
    uint32_t status = GPU_STATUS;
    int isPalConsole = *((const char*)0xbfc7ff52) == 'E';
    int isPal = (status & 0x00100000) != 0;
    uint32_t hlinesPerSecond;
    if (isPal && isPalConsole) {
        hlinesPerSecond = 15625;   // 312.5 * 50.000
    } else if (isPal && !isPalConsole) {
        hlinesPerSecond = 15769;   // 312.5 * 50.460
    } else if (!isPal && isPalConsole) {
        hlinesPerSecond = 15607;   // 262.5 * 59.393 (approx)
    } else {
        hlinesPerSecond = 15734;   // 262.5 * 59.940
    }
    // s_tickRateFP is 16.16 fixed-point Hz.
    // hblanks = hlinesPerSecond / tickRate
    // To avoid losing precision: hblanks = (hlinesPerSecond << 16) / s_tickRateFP
    uint32_t rate = s_tickRateFP > 0 ? s_tickRateFP : 50 << 16;
    uint32_t num = hlinesPerSecond << 16;
    uint32_t whole = num / rate;
    uint32_t rem = num % rate;
    // Long division for the 16 fractional bits. rem < rate, so comparing
    // rem against rate - rem doubles it without overflowing 32 bits.
    uint32_t frac = 0;
    for (unsigned i = 0; i < 16; i++) {
        frac <<= 1;
        if (rem >= rate - rem) {
            rem -= rate - rem;
            frac |= 1;
        } else {
            rem <<= 1;
        }
    }
    SPD_hblanks = whole;
    // Intervals of 65536 hblanks or more (tick rates under about 0.24 Hz)
    // do not fit in 16.16; saturate.
    SPD_hblanksFP = whole > 0xffff ? 0xffffffff : (whole << 16) | frac;
}

// Read a packet header. Returns the type in the upper 8 bits of the return
// value and the payload length in 32-bit words in the lower 24 bits.
static inline uint32_t readPacketHeader(const uint32_t* ptr) { return *ptr; }

static inline uint8_t packetType(uint32_t header) { return (header >> 24) & 0xff; }

static inline uint32_t packetLength(uint32_t header) { return header & 0x00ffffff; }

// Apply a macro invocation: look up macro by index, apply writes with voice offset.
static void applyMacro(uint16_t macroIdx, uint16_t voice) {
    if (macroIdx >= s_macroCount) return;
    volatile uint16_t* spuBase = (volatile uint16_t*)0x1f801c00;
    struct SPDMacro* macro = &s_macros[macroIdx];
    uint16_t voiceOffset = voice * 0x10;
    for (uint8_t i = 0; i < macro->writeCount; i++) {
        uint16_t offset = macro->writes[i].offset + voiceOffset;
        spuBase[offset / 2] = macro->writes[i].value;
    }
}

// Apply a batch of register writes from a packet payload.
// Virtual register addresses:
//   0xEFFF = inline wait (value = tick count)
//   0xF000+ = macro invocation (offset & 0x0FFF = macroIndex, value = voice)
// Stops at the first inline wait of a nonzero tick count, which pauses before the next word:
// the words after it are kept in s_regTail for when the wait is over. Returns the wait's tick
// count, or 0 if the whole payload was applied.
static uint32_t applyRegWrites(const uint32_t* payload, uint32_t count) {
    volatile uint16_t* spuBase = (volatile uint16_t*)0x1f801c00;
    s_regTailCount = 0;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t word = payload[i];
        uint16_t offset = (word >> 16) & 0xffff;
        uint16_t value = word & 0xffff;
        if (offset == 0xEFFF) {
            // Inline wait - consecutive ones add up, as each pauses in turn
            if (value > 0) {
                s_regTail = payload + i + 1;
                s_regTailCount = count - i - 1;
                return value;
            }
        } else if (offset >= 0xF000) {
            // Macro invocation
            applyMacro(offset & 0x0FFF, value);
        } else {
            spuBase[offset / 2] = value;
        }
    }
    return 0;
}

unsigned SPD_Check(const void* data, uint32_t size) {
    if (size < 16) return 0;
    const uint8_t* p = (const uint8_t*)data;
    for (int i = 0; i < 16; i++) {
        if (p[i] != s_magic[i]) return 0;
    }
    return 1;
}

// Parse packets from a buffer, optionally skipping sample uploads.
static void parsePackets(const uint8_t* base, uint32_t size, int skipSamples) {
    const uint32_t* ptr = (const uint32_t*)(base + 16);
    const uint32_t* end = (const uint32_t*)(base + size);

    while (ptr < end) {
        uint32_t header = readPacketHeader(ptr);
        uint8_t type = packetType(header);
        uint32_t len = packetLength(header);
        const uint32_t* payload = ptr + 1;

        switch (type) {
            case PKT_ORDER_TABLE:
                if (base == s_fileBase && len >= 2) s_orderTableCount++;
                break;

            case PKT_SUBSONG_TBL:
                if (base == s_fileBase && s_subsongTable == NULL) {
                    s_subsongTable = ptr;
                }
                break;

            case PKT_PATTERN_HDR:
                if (len >= 1 && SPD_PatternCount < MAX_PATTERNS) {
                    s_patternOffsets[SPD_PatternCount] = payload[0];
                    SPD_PatternCount++;
                }
                break;

            case PKT_MACRO_DEF:
                if (len >= 2) {
                    uint16_t macroIdx = payload[0] & 0xffff;
                    if (macroIdx < MAX_MACROS) {
                        uint32_t writeCount = len - 1;
                        if (writeCount > MAX_MACRO_WRITES) writeCount = MAX_MACRO_WRITES;
                        s_macros[macroIdx].writeCount = (uint8_t)writeCount;
                        for (uint32_t j = 0; j < writeCount; j++) {
                            uint32_t word = payload[1 + j];
                            s_macros[macroIdx].writes[j].offset = (word >> 16) & 0xffff;
                            s_macros[macroIdx].writes[j].value = word & 0xffff;
                        }
                        if (macroIdx >= s_macroCount) s_macroCount = macroIdx + 1;
                    }
                }
                break;

            case PKT_SAMPLE_DIR:
                if (len >= 1) {
                    SPD_SampleCount = payload[0];
                    if (SPD_SampleCount > MAX_SAMPLES) SPD_SampleCount = MAX_SAMPLES;
                    for (unsigned i = 0; i < SPD_SampleCount; i++) {
                        uint32_t w0 = payload[1 + i * 2];
                        uint32_t w1 = payload[1 + i * 2 + 1];
                        s_samples[i].spuAddr = (w0 >> 16) & 0xffff;
                        s_samples[i].length = w0 & 0xffff;
                        s_samples[i].loopAddr = (w1 >> 16) & 0xffff;
                        s_samples[i].flags = w1 & 0xffff;
                    }
                }
                break;

            case PKT_SAMPLE_DATA:
                if (!skipSamples && len >= 1) {
                    uint32_t baseAddr = payload[0];         // in 8-byte units
                    uint32_t dataSize = (len - 1) * 4;      // remaining payload in bytes
                    SPUUpload(baseAddr * 8, (const uint8_t*)&payload[1], dataSize);
                }
                break;

            case PKT_VOICE_COUNT:
                if (len >= 1) {
                    SPD_VoiceCount = payload[0];
                    if (SPD_VoiceCount > 24) SPD_VoiceCount = 24;
                }
                break;

            default:
                // Skip unknown packets (metadata, etc.)
                break;
        }

        ptr = payload + len;
    }
}

// Find an order table packet by its ordinal position in the file, counted as parsePackets does.
static const uint32_t* findOrderTable(unsigned index) {
    const uint32_t* ptr = (const uint32_t*)(s_fileBase + 16);
    const uint32_t* end = (const uint32_t*)(s_fileBase + s_fileSize);
    while (ptr < end) {
        uint32_t header = readPacketHeader(ptr);
        uint32_t len = packetLength(header);
        if (packetType(header) == PKT_ORDER_TABLE && len >= 2 && index-- == 0) return ptr;
        ptr = ptr + 1 + len;
    }
    return NULL;
}

// Load the order table of a subsong: the subsong table maps subsongs to order tables, and
// without one, subsongs are the order tables in file order.
static int loadOrderTable(unsigned subsong) {
    if (subsong >= SPD_SubsongCount) return 0;
    unsigned index = s_subsongTable ? s_subsongTable[1 + subsong] : subsong;
    if (index >= s_orderTableCount) return 0;
    const uint32_t* table = findOrderTable(index);
    if (!table) return 0;
    const uint32_t* payload = table + 1;
    s_orderFlags = payload[0];
    s_orderLoopTarget = payload[1];
    SPD_OrderCount = packetLength(*table) - 2;
    if (SPD_OrderCount > MAX_ORDERS) SPD_OrderCount = MAX_ORDERS;
    for (unsigned i = 0; i < SPD_OrderCount; i++) {
        s_orderTable[i] = payload[2 + i] & 0xffff;
    }
    return 1;
}

// Find the rate the song starts at: the last one outside of the pattern streams, wherever it is in
// the file, as the ones inside are only for when they are played. Without any, the first one inside.
static void findStartRate() {
    const uint32_t* ptr = (const uint32_t*)(s_fileBase + 16);
    const uint32_t* end = (const uint32_t*)(s_fileBase + s_fileSize);
    uint32_t lastEnd = 0;  // offset of the last end of pattern so far
    s_startRate = NULL;
    while (ptr < end) {
        uint32_t header = readPacketHeader(ptr);
        uint32_t len = packetLength(header);
        uint32_t offset = (const uint8_t*)ptr - s_fileBase;
        if (packetType(header) == PKT_END_PATTERN) {
            lastEnd = offset;
        } else if (packetType(header) == PKT_TICK_RATE && len >= 1) {
            // Without an order table, the whole file is the stream.
            int inside = s_orderTableCount == 0;
            for (unsigned i = 0; i < SPD_PatternCount; i++) {
                if (s_patternOffsets[i] > lastEnd && s_patternOffsets[i] <= offset) inside = 1;
            }
            if (!inside || s_startRate == NULL) s_startRate = ptr + 1;
        }
        ptr = ptr + 1 + len;
    }
}

static void resetTickRate() {
    s_tickRateFP = s_startRate ? s_startRate[0] : 50 << 16;
    updateHblanks();
}

static unsigned loadInternal(const void* data, uint32_t size,
                             const void* sampleData, uint32_t sampleSize) {
    if (!SPD_Check(data, size)) return 0;

    SPUInit();

    s_fileBase = (const uint8_t*)data;
    s_fileSize = size;
    s_stream = NULL;
    s_loopPoint = NULL;
    s_streamEnd = NO_STREAM_END;
    s_waitRemaining = 0;
    s_regTailCount = 0;
    SPD_VoiceCount = 24;
    SPD_OrderCount = 0;
    SPD_CurrentOrder = 0;
    SPD_PatternCount = 0;
    SPD_SampleCount = 0;
    SPD_ChangeOrderNextTick = 0;
    SPD_NextOrder = 0;
    s_orderFlags = 0;
    s_orderLoopTarget = 0;
    s_orderTableCount = 0;
    s_subsongTable = NULL;
    SPD_SubsongCount = 0;
    s_macroCount = 0;

    if (sampleData && sampleSize > 16) {
        // Load samples from separate file, skip samples in main file
        if (SPD_Check(sampleData, sampleSize)) {
            parsePackets((const uint8_t*)sampleData, sampleSize, 0);
        }
        parsePackets(s_fileBase, size, 1);
    } else if (sampleData == NULL) {
        // Samples already in SPU RAM, skip sample upload
        parsePackets(s_fileBase, size, 1);
    } else {
        // Self-contained file: load everything including samples
        parsePackets(s_fileBase, size, 0);
    }

    // Reset all 24 voices
    for (unsigned i = 0; i < 24; i++) spuResetVoice(i);

    SPUUnMute();

    // Calculate hblank timing
    findStartRate();
    resetTickRate();

    SPD_SubsongCount = s_subsongTable ? packetLength(*s_subsongTable) : s_orderTableCount;
    // A subsong table pointing subsong 0 at an order table the file lacks makes the file invalid.
    if (SPD_SubsongCount > 0 && !loadOrderTable(0)) return 0;
    if (SPD_SubsongCount > 0 && SPD_OrderCount > 0 && s_orderTable[0] >= SPD_PatternCount) return 0;

    // Position stream at the first pattern if we have an order table
    if (SPD_OrderCount > 0 && SPD_PatternCount > 0) {
        SPD_CurrentOrder = 0;
        uint16_t patIdx = s_orderTable[0];
        if (patIdx < SPD_PatternCount) {
            s_stream = (const uint32_t*)(s_fileBase + s_patternOffsets[patIdx]);
        }
    }

    // Without one, the whole file is the stream
    if (SPD_SubsongCount == 0) {
        s_stream = (const uint32_t*)(s_fileBase + 16);
        s_streamEnd = (const uint32_t*)(s_fileBase + size);
    }

    return SPD_VoiceCount;
}

unsigned SPD_Load(const void* data, uint32_t size) {
    return loadInternal(data, size, (const void*)-1, 0);
}

unsigned SPD_LoadEx(const void* data, uint32_t size,
                    const void* sampleData, uint32_t sampleSize) {
    return loadInternal(data, size, sampleData, sampleSize);
}

void SPD_Seek(unsigned order) {
    if (order >= SPD_OrderCount) return;

    uint16_t patIdx = s_orderTable[order];
    if (patIdx >= SPD_PatternCount) return;

    SPD_CurrentOrder = order;
    s_stream = (const uint32_t*)(s_fileBase + s_patternOffsets[patIdx]);
    s_loopPoint = NULL;
    s_waitRemaining = 0;
    s_regTailCount = 0;
}

void SPD_SelectSubsong(unsigned subsong) {
    if (!loadOrderTable(subsong)) return;
    resetTickRate();
    SPD_ChangeOrderNextTick = 0;
    s_stream = NULL;
    s_loopPoint = NULL;
    s_waitRemaining = 0;
    s_regTailCount = 0;
    SPD_CurrentOrder = 0;
    SPD_Seek(0);
}

static void advanceOrder() {
    SPD_CurrentOrder++;
    if (SPD_CurrentOrder >= SPD_OrderCount) {
        if (s_orderFlags & 1) {
            // Loop
            SPD_CurrentOrder = s_orderLoopTarget;
        } else {
            // Stop - park at last order
            SPD_CurrentOrder = SPD_OrderCount - 1;
            s_stream = NULL;
            return;
        }
    }

    uint16_t patIdx = s_orderTable[SPD_CurrentOrder];
    if (patIdx < SPD_PatternCount) {
        s_stream = (const uint32_t*)(s_fileBase + s_patternOffsets[patIdx]);
    } else {
        s_stream = NULL;
    }
    s_loopPoint = NULL;
}

void SPD_Poll() {
    if (SPD_ChangeOrderNextTick) {
        SPD_ChangeOrderNextTick = 0;
        SPD_Seek(SPD_NextOrder);
    }

    if (s_waitRemaining > 0) {
        s_waitRemaining--;
        return;
    }

    // Finish a register write packet that an inline wait paused.
    if (s_regTailCount > 0) {
        uint32_t waitTicks = applyRegWrites(s_regTail, s_regTailCount);
        if (waitTicks > 0) {
            s_waitRemaining = waitTicks - 1;
            return;
        }
    }

    if (s_stream == NULL) return;

    // Process packets until we hit a wait or run out of stream. Passing through more orders than
    // the song has, without a wait, means a loop that never waits: stop rather than spin.
    unsigned ordersWalked = 0;
    while (1) {
        if (s_stream >= s_streamEnd) {
            s_stream = NULL;
            return;
        }
        uint32_t header = readPacketHeader(s_stream);
        uint8_t type = packetType(header);
        uint32_t len = packetLength(header);
        const uint32_t* payload = s_stream + 1;

        switch (type) {
            case PKT_REG_WRITE: {
                uint32_t waitTicks = applyRegWrites(payload, len);
                // This poll is the first of the wait's ticks.
                if (waitTicks > 0) {
                    s_waitRemaining = waitTicks - 1;
                    s_stream = payload + len;
                    return;
                }
                break;
            }

            case PKT_WAIT:
                if (len >= 1 && payload[0] > 0) {
                    s_waitRemaining = payload[0] - 1;
                    s_stream = payload + len;
                    return;
                }
                break;

            case PKT_END_PATTERN:
                if (++ordersWalked > SPD_OrderCount) {
                    s_stream = NULL;
                    return;
                }
                // The order table loops back into this same pattern: resume at its loop point.
                if (s_loopPoint != NULL && (s_orderFlags & 1) && SPD_CurrentOrder + 1 >= SPD_OrderCount &&
                    s_orderLoopTarget == SPD_CurrentOrder) {
                    s_stream = s_loopPoint;
                    continue;
                }
                s_stream = payload + len;
                advanceOrder();
                if (s_stream == NULL) return;
                continue;

            case PKT_LOOP_POINT:
                s_loopPoint = s_stream;
                break;

            case PKT_TICK_RATE:
                if (len >= 1) {
                    s_tickRateFP = payload[0];
                    updateHblanks();
                }
                break;

            default:
                // Skip unknown packets in the stream
                break;
        }

        s_stream = payload + len;
    }
}

void SPD_SetMasterVolume(uint32_t volume) {
    // The register takes more as a negative volume, or as a sweep.
    if (volume > 0x3fff) volume = 0x3fff;
    s_masterVolume = volume;
    SPU_VOL_MAIN_LEFT = volume;
    SPU_VOL_MAIN_RIGHT = volume;
}

void SPD_PlaySoundEffect(unsigned voice, unsigned sampleID, uint16_t pitch, int16_t volume) {
    if (voice >= 24) return;
    if (sampleID >= SPD_SampleCount) return;

    struct SPDSampleInfo* sample = &s_samples[sampleID];

    // The song may have just keyed voices of its own, let the SPU see that first.
    spuWaitKeys();

    // Key off first
    uint32_t voiceBit = 1 << voice;
    SPU_KEY_OFF_LOW = voiceBit & 0xffff;
    SPU_KEY_OFF_HIGH = (voiceBit >> 16) & 0xffff;

    SPU_VOICES[voice].volumeLeft = volume;
    SPU_VOICES[voice].volumeRight = volume;
    SPU_VOICES[voice].sampleStartAddr = sample->spuAddr;
    SPU_VOICES[voice].sampleRate = pitch;
    SPU_VOICES[voice].adsrLo = 0x00ff;  // fastest attack, slowest decay, max sustain level
    SPU_VOICES[voice].adsrHi = 0x000a;  // fastest sustain increase, linear release in ~46 ms
    // No repeat address write needed - loop points are in the ADPCM block flags

    // Key on
    SPU_KEY_ON_LOW = voiceBit & 0xffff;
    SPU_KEY_ON_HIGH = (voiceBit >> 16) & 0xffff;
    // And the next SPD_Poll or sound effect must not replace this one.
    spuWaitKeys();
}

void SPD_Silence() {
    SPUInit();
    for (unsigned i = 0; i < 24; i++) {
        spuResetVoice(i);
    }
    s_stream = NULL;
    s_waitRemaining = 0;
    s_regTailCount = 0;
    // The song and its samples are still loaded, and SPD_Seek starts it again.
    SPUUnMute();
}
