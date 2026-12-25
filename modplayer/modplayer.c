/*

MIT License

Copyright (c) 2021 PCSX-Redux authors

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

#include "modplayer/modplayer.h"

#include <stddef.h>
#include <stdint.h>

#include "common/hardware/dma.h"
#include "common/hardware/spu.h"
#include "common/hardware/spuinit.h"
#include "common/hardware/spuupload.h"

/* This code is a reverse engineering of the file MODPLAY.BIN, located in the zip file
   "Asm-Mod" from http://hitmen.c02.at/html/psx_tools.html, that has the CRC32 bb91769f. */

struct MODSampleData {
    char name[22];
    union {
        uint16_t length;
        uint8_t lenarr[2];
    };
    uint8_t finetune;
    uint8_t volume;
    uint16_t repeatLocation;
    uint16_t repeatLength;
};

struct MODFileFormat {
    char title[20];
    struct MODSampleData samples[31];
    uint8_t songLength;
    uint8_t padding;
    uint8_t patternTable[128];
    uint8_t signature[4];
};

struct SPUChannelData {
    uint16_t note;
    int16_t period;
    uint16_t slideTo;
    uint8_t slideSpeed;
    uint8_t volume;
    uint8_t sampleID;
    int8_t vibrato;
    uint8_t fx[4];
    uint16_t lastNote;   // the last entry of note's finetune row in MOD_PeriodTable
    uint32_t samplePos;  // MOD samples can be up to 128kB long
    uint16_t sampleOffset;
    uint8_t keyOns;
};

struct SpuInstrumentData {
    uint16_t baseAddress;
    uint8_t finetune;
    uint8_t volume;
    // The fields below are only used to locate 9xx sample offsets in the ADPCM data.
    uint16_t length;      // ADPCM bytes
    uint32_t loopStart;   // MOD sample bytes
    uint32_t loopLength;  // MOD sample bytes, 0 for one-shot samples
    uint8_t skip;         // MOD sample bytes dropped at the start of the sample
    uint8_t pad;          // silent samples inserted at the start of the ADPCM data
};

static struct SpuInstrumentData s_spuInstrumentData[31];

static uint16_t readBE16(const void* ptr) {
    const uint8_t* bytes = (const uint8_t*)ptr;
    return (bytes[0] << 8) | bytes[1];
}

// SPU address of an instrument, started at samplePos, in MOD sample bytes. The SPU can only start
// on a 16 bytes ADPCM block of 28 samples, so the position is rounded down to its block. This follows
// the layout modconv uses: the first word of the MOD sample is skipped, unless a loop starts at 0, and
// looped samples are front-padded with silence so that the loop starts on a block boundary. Both are
// derived from the instrument's loop fields, which modconv keeps from the MOD file. Files converted by
// older versions of modconv have no padding, and offsets into their looped samples can land a block late.
static uint32_t SPUInstrumentAddress(unsigned sampleID, uint32_t samplePos) {
    const struct SpuInstrumentData* instrument = &s_spuInstrumentData[sampleID];
    uint32_t address = instrument->baseAddress << 4;
    if (samplePos == 0) return address;
    if (instrument->loopLength != 0) {
        uint32_t loopEnd = instrument->loopStart + instrument->loopLength;
        // Past the loop end, MOD players are back into the loop.
        if (samplePos >= loopEnd) {
            samplePos = instrument->loopStart + (samplePos - instrument->loopStart) % instrument->loopLength;
        }
    }
    if (samplePos < instrument->skip) samplePos = instrument->skip;
    uint32_t offset = (instrument->pad + samplePos - instrument->skip) / 28 * 16;
    if ((offset + 16) >= instrument->length) {
        // Past the end of a one-shot sample: its last block is the silent loop block.
        offset = instrument->length >= 16 ? instrument->length - 16 : 0;
    }
    return address + offset;
}

static void SPUUploadInstruments(uint32_t SpuAddr, const uint8_t* data, uint32_t size) {
    spuUploadRAM(SpuAddr, data, size);
}

static void SPUUnMute() { SPU_CTRL = 0xc000 | spuCDAudio(); }

static uint32_t s_masterVolume = 16384;

static void SPUSetVoiceVolume(int voiceID, uint32_t left, uint32_t right) {
    SPU_VOICES[voiceID].volumeLeft = (left * s_masterVolume) >> 16;
    SPU_VOICES[voiceID].volumeRight = (right * s_masterVolume) >> 16;
}

static void SPUSetStartAddress(int voiceID, uint32_t spuAddr) { SPU_VOICES[voiceID].sampleStartAddr = spuAddr >> 3; }

static void SPUKeyOn(uint32_t voiceBits) {
    SPU_KEY_ON_LOW = voiceBits;
    SPU_KEY_ON_HIGH = voiceBits >> 16;
}

static void SPUKeyOff(uint32_t voiceBits) {
    SPU_KEY_OFF_LOW = voiceBits;
    SPU_KEY_OFF_HIGH = voiceBits >> 16;
}

// An empty instrument has no SPU data of its own, and its address is the next instrument's.
// Play silence for it instead, like pt2-clone does, by stopping the voice rather than keying it on.
static void SPUKeyOnInstrument(int voiceID, unsigned sampleID) {
    // The SPU looks at the key registers once every two samples, and only finds the last write in them.
    // Wait for it to see the previous channel's first.
    spuWaitKeys();
    if (s_spuInstrumentData[sampleID].length == 0) {
        SPUKeyOff(1 << voiceID);
    } else {
        const struct SpuInstrumentData* instrument = &s_spuInstrumentData[sampleID];
        if (instrument->loopLength != 0) {
            // A 9xx offset can start the voice past the block that sets the repeat address, and a key on
            // leaves the last sample's there.
            uint32_t loop = (instrument->pad + instrument->loopStart - instrument->skip) / 28 * 16;
            SPU_VOICES[voiceID].sampleRepeatAddr = ((instrument->baseAddress << 4) + loop) >> 3;
        }
        SPUKeyOn(1 << voiceID);
    }
}

static void SPUSetVoiceSampleRate(int voiceID, uint16_t sampleRate) { SPU_VOICES[voiceID].sampleRate = sampleRate; }

unsigned MOD_Check(const struct MODFileFormat* module) {
    const char* s = module->signature;
    unsigned channels = 0;
    if ((s[0] == 'H') && (s[1] == 'I') && (s[2] == 'T')) {
        channels = module->signature[3] - '0';
    } else if ((s[0] == 'H') && (s[1] == 'M')) {
        channels = ((module->signature[2] - '0') * 10) + module->signature[3] - '0';
    }
    // One SPU voice per channel.
    return channels <= 24 ? channels : 0;
}

unsigned MOD_Channels = 0;
unsigned MOD_SongLength = 0;
// original code keeps this one to the very beginning of the file,
// while this code keeps the pointer to the beginning of the order table
static const uint8_t* MOD_ModuleData = NULL;
unsigned MOD_CurrentOrder = 0;
unsigned MOD_CurrentPattern = 0;
unsigned MOD_CurrentRow = 0;
unsigned MOD_Speed = 0;
unsigned MOD_Tick = 0;
// this never seems to be updated in the original code, which is a
// mistake; the F command handler was all wrong
unsigned MOD_BPM = 0;
// original code keeps this one to the NEXT row,
// while this code keeps the pointer to the CURRENT row
const uint8_t* MOD_RowPointer = NULL;
int MOD_ChangeRowNextTick = 0;
unsigned MOD_NextRow = 0;
int MOD_ChangeOrderNextTick = 0;
unsigned MOD_NextOrder = 0;
uint8_t MOD_PatternDelay = 0;
unsigned MOD_LoopStart = 0;
unsigned MOD_LoopCount = 0;
int MOD_Stereo = 0;
uint32_t MOD_hblanks;
uint32_t MOD_SampleRateScale = 4096;

// This function is now more of a helper to calculate the number of hsync
// values to wait until the next call to MOD_Poll. If the user wants to use
// another method, they will have to inspect MOD_BPM manually and make their
// own math based on their own timer.
static void MOD_SetBPM(unsigned bpm) {
    MOD_BPM = bpm;
    // The original code only uses 39000 here but the reality is a bit more
    // complex than that, as not all clocks are exactly the same, depending
    // on the machine's region, and the video mode selected.

    uint32_t status = GPU_STATUS;
    int isPalConsole = *((const char*)0xbfc7ff52) == 'E';
    int isPal = (status & 0x00100000) != 0;
    uint32_t base;
    if (isPal && isPalConsole) {          // PAL video on PAL console
        base = 39062;                     // 312.5 * 125 * 50.000 / 50 or 314 * 125 * 49.761 / 50
    } else if (isPal && !isPalConsole) {  // PAL video on NTSC console
        base = 39422;                     // 312.5 * 125 * 50.460 / 50 or 314 * 125 * 50.219 / 50
    } else if (!isPal && isPalConsole) {  // NTSC video on PAL console
        base = 38977;                     // 262.5 * 125 * 59.393 / 50 or 263 * 125 * 59.280 / 50
    } else {                              // NTSC video on NTSC console
        base = 39336;                     // 262.5 * 125 * 59.940 / 50 or 263 * 125 * 59.826 / 50
    }
    MOD_hblanks = base / bpm;
}

static struct SPUChannelData s_channelData[24];

static uint32_t loadInternal(const struct MODFileFormat* module, const uint8_t* sampleData) {
    spuInit(0x3800);
    MOD_Channels = MOD_Check(module);

    if (MOD_Channels == 0) return 0;

    uint32_t currentSpuAddress = 0x1010;
    for (unsigned i = 0; i < 31; i++) {
        s_spuInstrumentData[i].baseAddress = currentSpuAddress >> 4;
        s_spuInstrumentData[i].finetune = module->samples[i].finetune & 0x0f;
        s_spuInstrumentData[i].volume = module->samples[i].volume;
        uint16_t length = module->samples[i].lenarr[0] * 0x100 + module->samples[i].lenarr[1];
        // These match the sample layout of modconv, see SPUInstrumentAddress.
        uint32_t loopStart = readBE16(&module->samples[i].repeatLocation) * 2;
        uint32_t loopLength = readBE16(&module->samples[i].repeatLength) * 2;
        if (loopLength <= 2) loopLength = 0;
        uint8_t skip = ((loopLength != 0) && (loopStart == 0)) ? 0 : 2;
        s_spuInstrumentData[i].length = length;
        s_spuInstrumentData[i].loopStart = loopStart;
        s_spuInstrumentData[i].loopLength = loopLength;
        s_spuInstrumentData[i].skip = skip;
        s_spuInstrumentData[i].pad = loopLength != 0 ? (28 - (loopStart - skip) % 28) % 28 : 0;
        currentSpuAddress += length;
    }

    MOD_SongLength = module->songLength;

    unsigned maxPatternID = 0;
    for (unsigned i = 0; i < 128; i++) {
        if (maxPatternID < module->patternTable[i]) maxPatternID = module->patternTable[i];
    }

    MOD_ModuleData = (const uint8_t*)&module->patternTable[0];

    if (sampleData && (sampleData != (const uint8_t*)-1)) {
        SPUUploadInstruments(0x1010, sampleData, currentSpuAddress - 0x1010);
    } else if (sampleData == NULL) {
        SPUUploadInstruments(0x1010, MOD_ModuleData + 4 + 128 + MOD_Channels * 0x100 * (maxPatternID + 1),
                             currentSpuAddress - 0x1010);
    }

    MOD_CurrentOrder = 0;
    MOD_CurrentPattern = module->patternTable[0];
    MOD_CurrentRow = 0;
    MOD_Speed = 6;
    MOD_Tick = 6;
    MOD_RowPointer = MOD_ModuleData + 4 + 128 + MOD_CurrentPattern * MOD_Channels * 0x100;
    // original code goes only up to MOD_Channels; let's reset all 24
    for (unsigned i = 0; i < 24; i++) spuResetVoice(i);
    MOD_ChangeRowNextTick = 0;
    MOD_ChangeOrderNextTick = 0;
    MOD_LoopStart = 0;
    MOD_LoopCount = 0;

    // these two are erroneously missing from the original code, at
    // least for being able to play more than one music
    MOD_PatternDelay = 0;
    __builtin_memset(s_channelData, 0, sizeof(s_channelData));

    SPUUnMute();

    // this one is also missing, and is necessary, for being able to call MOD_Load
    // after another song that changed the tempo previously
    MOD_SetBPM(125);

    // the original code would do:
    // return MOD_Channels;
    // but we are returning the size for the MOD_Relocate call
    return 4 + 128 + MOD_Channels * 0x100 * (maxPatternID + 1);
}

uint32_t MOD_Load(const struct MODFileFormat* module) { return loadInternal(module, NULL); }

unsigned MOD_LoadEx(const struct MODFileFormat* module, const uint8_t* sampleData) {
    loadInternal(module, sampleData ? sampleData : (const uint8_t*)-1);
    return MOD_Channels;
}

void MOD_Silence() {
    spuInit(0x3800);
    for (unsigned i = 0; i < 24; i++) {
        spuResetVoice(i);
    }
}

void MOD_Relocate(uint8_t* s1) {
    if (MOD_ModuleData == s1) return;
    unsigned maxPatternID = 0;
    for (unsigned i = 0; i < 128; i++) {
        if (maxPatternID < MOD_ModuleData[i]) maxPatternID = MOD_ModuleData[i];
    }

    size_t n = 4 + 128 + MOD_Channels * 0x100 * (maxPatternID + 1);

    const uint8_t* s2 = MOD_ModuleData;
    size_t i;

    MOD_RowPointer = s1 + (MOD_RowPointer - MOD_ModuleData);
    MOD_ModuleData = s1;

    if (s1 < s2) {
        for (i = 0; i < n; i++) *s1++ = *s2++;
    } else if (s1 > s2) {
        s1 += n;
        s2 += n;
        for (i = 0; i < n; i++) *--s1 = *--s2;
    }
}

static const uint8_t MOD_SineTable[32] = {
    0x00, 0x18, 0x31, 0x4a, 0x61, 0x78, 0x8d, 0xa1, 0xb4, 0xc5, 0xd4, 0xe0, 0xeb, 0xf4, 0xfa, 0xfd,
    0xff, 0xfd, 0xfa, 0xf4, 0xeb, 0xe0, 0xd4, 0xc5, 0xb4, 0xa1, 0x8d, 0x78, 0x61, 0x4a, 0x31, 0x18,
};

//   C    C#   D    D#   E    F    F#   G    G#   A    A#   B
const uint16_t MOD_PeriodTable[36 * 16] = {
    856, 808, 762, 720, 678, 640, 604, 570, 538, 508, 480, 453,  // octave 1 tune 0
    428, 404, 381, 360, 339, 320, 302, 285, 269, 254, 240, 226,  // octave 2 tune 0
    214, 202, 190, 180, 170, 160, 151, 143, 135, 127, 120, 113,  // octave 3 tune 0
    850, 802, 757, 715, 674, 637, 601, 567, 535, 505, 477, 450,  // octave 1 tune 1
    425, 401, 379, 357, 337, 318, 300, 284, 268, 253, 239, 225,  // octave 2 tune 1
    213, 201, 189, 179, 169, 159, 150, 142, 134, 126, 119, 113,  // octave 3 tune 1
    844, 796, 752, 709, 670, 632, 597, 563, 532, 502, 474, 447,  // octave 1 tune 2
    422, 398, 376, 355, 335, 316, 298, 282, 266, 251, 237, 224,  // octave 2 tune 2
    211, 199, 188, 177, 167, 158, 149, 141, 133, 125, 118, 112,  // octave 3 tune 2
    838, 791, 746, 704, 665, 628, 592, 559, 528, 498, 470, 444,  // octave 1 tune 3
    419, 395, 373, 352, 332, 314, 296, 280, 264, 249, 235, 222,  // octave 2 tune 3
    209, 198, 187, 176, 166, 157, 148, 140, 132, 125, 118, 111,  // octave 3 tune 3
    832, 785, 741, 699, 660, 623, 588, 555, 524, 495, 467, 441,  // octave 1 tune 4
    416, 392, 370, 350, 330, 312, 294, 278, 262, 247, 233, 220,  // octave 2 tune 4
    208, 196, 185, 175, 165, 156, 147, 139, 131, 124, 117, 110,  // octave 3 tune 4
    826, 779, 736, 694, 655, 619, 584, 551, 520, 491, 463, 437,  // octave 1 tune 5
    413, 390, 368, 347, 328, 309, 292, 276, 260, 245, 232, 219,  // octave 2 tune 5
    206, 195, 184, 174, 164, 155, 146, 138, 130, 123, 116, 109,  // octave 3 tune 5
    820, 774, 730, 689, 651, 614, 580, 547, 516, 487, 460, 434,  // octave 1 tune 6
    410, 387, 365, 345, 325, 307, 290, 274, 258, 244, 230, 217,  // octave 2 tune 6
    205, 193, 183, 172, 163, 154, 145, 137, 129, 122, 115, 109,  // octave 3 tune 6
    814, 768, 725, 684, 646, 610, 575, 543, 513, 484, 457, 431,  // octave 1 tune 7
    407, 384, 363, 342, 323, 305, 288, 272, 256, 242, 228, 216,  // octave 2 tune 7
    204, 192, 181, 171, 161, 152, 144, 136, 128, 121, 114, 108,  // octave 3 tune 7
    907, 856, 808, 762, 720, 678, 640, 604, 570, 538, 508, 480,  // octave 1 tune -8
    453, 428, 404, 381, 360, 339, 320, 302, 285, 269, 254, 240,  // octave 2 tune -8
    226, 214, 202, 190, 180, 170, 160, 151, 143, 135, 127, 120,  // octave 3 tune -8
    900, 850, 802, 757, 715, 675, 636, 601, 567, 535, 505, 477,  // octave 1 tune -7
    450, 425, 401, 379, 357, 337, 318, 300, 284, 268, 253, 238,  // octave 2 tune -7
    225, 212, 200, 189, 179, 169, 159, 150, 142, 134, 126, 119,  // octave 3 tune -7
    894, 844, 796, 752, 709, 670, 632, 597, 563, 532, 502, 474,  // octave 1 tune -6
    447, 422, 398, 376, 355, 335, 316, 298, 282, 266, 251, 237,  // octave 2 tune -6
    223, 211, 199, 188, 177, 167, 158, 149, 141, 133, 125, 118,  // octave 3 tune -6
    887, 838, 791, 746, 704, 665, 628, 592, 559, 528, 498, 470,  // octave 1 tune -5
    444, 419, 395, 373, 352, 332, 314, 296, 280, 264, 249, 235,  // octave 2 tune -5
    222, 209, 198, 187, 176, 166, 157, 148, 140, 132, 125, 118,  // octave 3 tune -5
    881, 832, 785, 741, 699, 660, 623, 588, 555, 524, 494, 467,  // octave 1 tune -4
    441, 416, 392, 370, 350, 330, 312, 294, 278, 262, 247, 233,  // octave 2 tune -4
    220, 208, 196, 185, 175, 165, 156, 147, 139, 131, 123, 117,  // octave 3 tune -4
    875, 826, 779, 736, 694, 655, 619, 584, 551, 520, 491, 463,  // octave 1 tune -3
    437, 413, 390, 368, 347, 328, 309, 292, 276, 260, 245, 232,  // octave 2 tune -3
    219, 206, 195, 184, 174, 164, 155, 146, 138, 130, 123, 116,  // octave 3 tune -3
    868, 820, 774, 730, 689, 651, 614, 580, 547, 516, 487, 460,  // octave 1 tune -2
    434, 410, 387, 365, 345, 325, 307, 290, 274, 258, 244, 230,  // octave 2 tune -2
    217, 205, 193, 183, 172, 163, 154, 145, 137, 129, 122, 115,  // octave 3 tune -2
    862, 814, 768, 725, 684, 646, 610, 575, 543, 513, 484, 457,  // octave 1 tune -1
    431, 407, 384, 363, 342, 323, 305, 288, 272, 256, 242, 228,  // octave 2 tune -1
    216, 203, 192, 181, 171, 161, 152, 144, 136, 128, 121, 114,  // octave 3 tune -1
};

static void setChannelPeriod(unsigned channel, int32_t period) {
    // A channel that hasn't played a note yet has no period.
    if (period < 1) return;
    SPUSetVoiceSampleRate(channel, ((((7093789 / (period * 2)) << 12) / 44100) * MOD_SampleRateScale) >> 12);
}

static void setChannelVolume(unsigned channel, uint32_t volume) {
    volume <<= 8;
    if (MOD_Stereo) {
        int pan = (channel ^ (channel >> 1)) & 1;
        SPUSetVoiceVolume(channel, pan == 0 ? volume : 0, pan == 0 ? 0 : volume);
    } else {
        SPUSetVoiceVolume(channel, volume, volume);
    }
}

static void setNote(struct SPUChannelData* channelData, unsigned sampleID, unsigned note) {
    unsigned row = s_spuInstrumentData[sampleID].finetune * 36;
    channelData->note = row + note;
    channelData->lastNote = row + 35;
}

static void MOD_UpdateEffect() {
    const uint8_t* rowPointer = MOD_RowPointer;
    const unsigned channels = MOD_Channels;
    for (unsigned channel = 0; channel < channels; channel++) {
        uint8_t effectNibble23 = rowPointer[3];
        uint8_t effectNibble1 = rowPointer[2] & 0x0f;
        uint8_t effectNibble2 = effectNibble23 & 0x0f;
        uint8_t effectNibble3 = effectNibble23 >> 4;

        uint8_t arpeggioTick;
        unsigned note;
        int32_t newPeriod;
        int16_t volume;
        uint16_t slideTo;
        uint8_t fx;
        uint32_t mutation;
        int8_t newValue;

        struct SPUChannelData* const channelData = &s_channelData[channel];

        switch (effectNibble1) {
            case 0:  // arpeggio
                if (effectNibble23 == 0) break;
                arpeggioTick = MOD_Tick;
                arpeggioTick %= 3;
                newPeriod = channelData->period;
                if ((arpeggioTick != 0) && (newPeriod != 0)) {
                    note = channelData->note + (arpeggioTick == 1 ? effectNibble3 : effectNibble2);
                    if (note > channelData->lastNote) note = channelData->lastNote;
                    newPeriod = MOD_PeriodTable[note];
                }
                setChannelPeriod(channel, newPeriod);
                break;
            case 1:  // portamento up
                newPeriod = channelData->period;
                newPeriod -= effectNibble23;
                if (newPeriod < 108) newPeriod = 108;
                channelData->period = newPeriod;
                setChannelPeriod(channel, newPeriod);
                break;
            case 2:  // portamento down
                newPeriod = channelData->period;
                newPeriod += effectNibble23;
                if (newPeriod > 907) newPeriod = 907;
                channelData->period = newPeriod;
                setChannelPeriod(channel, newPeriod);
                break;
            case 5:
                volume = channelData->volume;
                if (effectNibble23 < 0x10) {
                    volume -= effectNibble23;
                    if (volume < 0) volume = 0;
                } else {
                    volume += effectNibble3;
                    if (volume > 63) volume = 63;
                }
                channelData->volume = volume;
                setChannelVolume(channel, volume);
                /* fall through */
            case 3:  // glissando
                newPeriod = channelData->period;
                slideTo = channelData->slideTo;
                if (slideTo == 0) break;
                if (newPeriod < slideTo) {
                    newPeriod += channelData->slideSpeed;
                    if (newPeriod > slideTo) newPeriod = slideTo;
                } else if (newPeriod > slideTo) {
                    newPeriod -= channelData->slideSpeed;
                    if (newPeriod < slideTo) newPeriod = slideTo;
                }
                channelData->period = newPeriod;
                setChannelPeriod(channel, newPeriod);
                break;
            case 6:
                volume = channelData->volume;
                if (effectNibble23 < 0x10) {
                    volume -= effectNibble23;
                    if (volume < 0) volume = 0;
                } else {
                    volume += effectNibble3;
                    if (volume > 63) volume = 63;
                }
                channelData->volume = volume;
                setChannelVolume(channel, volume);
                /* fall through */
            case 4:  // vibrato
                mutation = channelData->vibrato & 0x1f;
                switch (channelData->fx[3] & 3) {
                    case 0:
                    case 3:  // 3 is technically random
                        mutation = MOD_SineTable[mutation];
                        break;
                    case 1:
                        if (channelData->vibrato < 0) {
                            mutation *= -8;
                            mutation += 0xff;
                        } else {
                            mutation *= 8;
                        }
                        break;
                    case 2:
                        mutation = 0xff;
                        break;
                }
                mutation *= channelData->fx[1] >> 4;
                mutation >>= 7;
                newPeriod = channelData->period;
                if (channelData->vibrato < 0) {
                    newPeriod -= mutation;
                } else {
                    newPeriod += mutation;
                }
                newValue = channelData->vibrato;
                newValue += channelData->fx[1] & 0x0f;
                if (newValue >= 32) newValue -= 64;
                channelData->vibrato = newValue;
                setChannelPeriod(channel, newPeriod);
                break;
            case 7:  // tremolo
                // fx[0] is the tremolo position, fx[2] holds speed (low) and depth (high),
                // and the tremolo waveform is the high nibble of fx[3] (E7x).
                mutation = channelData->fx[0] & 0x1f;
                switch ((channelData->fx[3] >> 4) & 3) {
                    case 0:
                    case 3:  // 3 is technically random
                        mutation = MOD_SineTable[mutation];
                        break;
                    case 1:
                        if (channelData->fx[0] & 0x80) {
                            mutation *= -8;
                            mutation += 0xff;
                        } else {
                            mutation *= 8;
                        }
                        break;
                    case 2:
                        mutation = 0xff;
                        break;
                }
                mutation *= channelData->fx[2] >> 4;
                mutation >>= 6;
                volume = channelData->volume;
                if (channelData->fx[0] & 0x80) {
                    volume -= mutation;
                } else {
                    volume += mutation;
                }
                newValue = channelData->fx[0] + (channelData->fx[2] & 0x0f);
                if (newValue >= 32) newValue -= 64;
                channelData->fx[0] = newValue;
                if (volume < 0) volume = 0;
                if (volume > 63) volume = 63;
                setChannelVolume(channel, volume);
                break;
            case 10:  // volume slide
                volume = channelData->volume;
                if (effectNibble23 < 0x10) {
                    volume -= effectNibble23;
                    if (volume < 0) volume = 0;
                } else {
                    volume += effectNibble3;
                    if (volume > 63) volume = 63;
                }
                channelData->volume = volume;
                setChannelVolume(channel, volume);
                break;
            case 14:  // extended
                switch (effectNibble3) {
                    case 9:  // retrigger sample
                        // this doesn't look right, we probably want to reset the sample location
                        // Tick 0 only gets here on the repeats of a delayed row. Like ProTracker, a row
                        // with a note doesn't retrigger on tick 0, even then.
                        if ((MOD_Tick == 0) && (((rowPointer[0] & 0x0f) << 8) | rowPointer[1])) break;
                        if (effectNibble2 && (MOD_Tick % effectNibble2) == 0) {
                            SPUKeyOnInstrument(channel, channelData->sampleID);
                            channelData->keyOns++;
                        }
                        break;
                    case 12:  // cut sample
                        if (MOD_Tick != effectNibble2) break;
                        channelData->volume = 0;
                        SPUSetVoiceVolume(channel, 0, 0);
                        break;
                    case 13:  // delay sample
                        if (MOD_Tick != effectNibble2) break;
                        if ((((rowPointer[0] & 0x0f) << 8) | rowPointer[1]) == 0) break;
                        SPUKeyOnInstrument(channel, channelData->sampleID);
                        channelData->keyOns++;
                        setChannelPeriod(channel, channelData->period);
                        break;
                }
                break;
        }

        rowPointer += 4;
    }
}

// Returns whether an E6x on the row jumps back to the loop's start.
static int MOD_UpdateRow() {
    const unsigned channels = MOD_Channels;
    int loop = -1;
    if (MOD_ChangeOrderNextTick) {
        unsigned newOrder = MOD_NextOrder;
        if (newOrder >= MOD_SongLength) newOrder = 0;
        MOD_CurrentRow = 0;
        MOD_CurrentOrder = newOrder;
        MOD_CurrentPattern = MOD_ModuleData[newOrder];
        MOD_LoopStart = 0;
        MOD_LoopCount = 0;
    }
    if (MOD_ChangeRowNextTick) MOD_CurrentRow = MOD_NextRow < 64 ? MOD_NextRow : 0;
    MOD_ChangeRowNextTick = 0;
    MOD_ChangeOrderNextTick = 0;
    MOD_RowPointer =
        MOD_ModuleData + 128 + 4 + MOD_CurrentPattern * MOD_Channels * 0x100 + MOD_CurrentRow * channels * 4;
    const uint8_t* rowPointer = MOD_RowPointer;

    for (unsigned channel = 0; channel < channels; channel++) {
        int16_t volume;
        struct SPUChannelData* const channelData = &s_channelData[channel];

        uint8_t effectNibble1 = rowPointer[2];
        uint8_t effectNibble23 = rowPointer[3];
        uint16_t nibble0 = rowPointer[0];
        unsigned sampleID = (nibble0 & 0xf0) | (effectNibble1 >> 4);
        uint8_t effectNibble2 = effectNibble23 & 0x0f;
        uint8_t effectNibble3 = effectNibble23 >> 4;
        unsigned period = ((nibble0 & 0x0f) << 8) | rowPointer[1];
        int32_t newPeriod;
        uint8_t fx;
        effectNibble1 &= 0x0f;
        // EDx starts the row's note on tick x, in MOD_UpdateEffect.
        int delayed = (effectNibble1 == 14) && (effectNibble3 == 13) && (effectNibble2 != 0) && (period != 0);

        // samplePos is where the channel's sample starts, like ProTracker's n_start: a sample number
        // resets it, and 9xx (xx * 256 MOD sample bytes, 900 reusing the channel's last offset) adds
        // to it, so notes without a sample number keep starting there. It needs to be known before
        // setting the start address below, which the original code did after, in the effects switch.
        if (sampleID != 0) channelData->samplePos = 0;
        if (effectNibble1 == 9) {
            if (effectNibble23 != 0) channelData->sampleOffset = effectNibble23 << 8;
            channelData->samplePos += channelData->sampleOffset;
        }
        if (sampleID != 0) {
            channelData->sampleID = --sampleID;
            volume = s_spuInstrumentData[sampleID].volume;
            if (volume > 63) volume = 63;
            channelData->volume = volume;
            if (effectNibble1 != 7) {
                setChannelVolume(channel, volume);
            }
            SPUSetStartAddress(channel, SPUInstrumentAddress(sampleID, channelData->samplePos));
        } else if (effectNibble1 == 9) {
            // 9xx without a sample number applies to the channel's current sample.
            SPUSetStartAddress(channel, SPUInstrumentAddress(channelData->sampleID, channelData->samplePos));
        }

        if (period != 0) {
            int periodIndex;
            // Scan the finetune 0 row from B-3 down to C-1 at index 0, and take the
            // nearest note for a period that isn't in it.
            for (periodIndex = 35; periodIndex > 0; periodIndex--) {
                if (MOD_PeriodTable[periodIndex] >= period) break;
            }
            if ((periodIndex < 35) && (MOD_PeriodTable[periodIndex] > period) &&
                ((MOD_PeriodTable[periodIndex] - period) > (period - MOD_PeriodTable[periodIndex + 1]))) {
                periodIndex++;
            }
            setNote(channelData, channelData->sampleID, periodIndex);
            fx = channelData->fx[3];
            if ((fx & 0x0f) < 4) {
                channelData->vibrato = 0;
            }
            if ((fx >> 4) < 4) {
                channelData->fx[0] = 0;
            }
            // A slide needs a note to start from: without one, start at the target.
            if (((effectNibble1 != 3) && (effectNibble1 != 5)) || (channelData->period == 0)) {
                if (!delayed) {
                    SPUKeyOnInstrument(channel, channelData->sampleID);
                    channelData->keyOns++;
                } else {
                    // The previous note plays on until then.
                    setChannelPeriod(channel, channelData->period);
                }
                channelData->period = MOD_PeriodTable[channelData->note];
            }
        }
        // An arpeggio or a vibrato on the previous row leaves the voice off its note.
        if (!delayed) setChannelPeriod(channel, channelData->period);

        switch (effectNibble1) {
            case 3:  // glissando
                if (effectNibble23 != 0) {
                    channelData->slideSpeed = effectNibble23;
                }
                /* fall through */
            case 5:  // glissando at the last speed, with a volume slide
                if (period != 0) {
                    channelData->slideTo = MOD_PeriodTable[channelData->note];
                }
                break;
            case 4:  // vibrato
                if (effectNibble3 != 0) {
                    fx = channelData->fx[1];
                    fx &= ~0x0f;
                    fx |= effectNibble3;
                    channelData->fx[1] = fx;
                }
                if (effectNibble2 != 0) {
                    fx = channelData->fx[1];
                    fx &= ~0xf0;
                    fx |= effectNibble2 << 4;
                    channelData->fx[1] = fx;
                }
                break;
            case 7:  // tremolo
                if (effectNibble3 != 0) {
                    fx = channelData->fx[2];
                    fx &= ~0x0f;
                    fx |= effectNibble3;
                    channelData->fx[2] = fx;
                }
                if (effectNibble2 != 0) {
                    fx = channelData->fx[2];
                    fx &= ~0xf0;
                    fx |= effectNibble2 << 4;
                    channelData->fx[2] = fx;
                }
                break;
            case 9:  // sample jump, handled above
                break;
            case 11:  // order jump
                if (!MOD_ChangeOrderNextTick) {
                    MOD_ChangeOrderNextTick = 1;
                    MOD_NextOrder = effectNibble23;
                }
                break;
            case 12:  // set volume
                volume = effectNibble23;
                if (volume > 64) volume = 63;
                channelData->volume = volume;
                setChannelVolume(channel, volume);
                break;
            case 13:  // pattern break
                if (!MOD_ChangeRowNextTick) {
                    MOD_ChangeRowNextTick = 1;
                    MOD_NextRow = effectNibble3 * 10 + effectNibble2;
                }
                break;
            case 14:  // extended
                switch (effectNibble3) {
                    case 1:  // fineslide up
                        newPeriod = channelData->period;
                        newPeriod -= effectNibble2;
                        if (newPeriod < 108) newPeriod = 108;
                        channelData->period = newPeriod;
                        setChannelPeriod(channel, newPeriod);
                        break;
                    case 2:  // fineslide down
                        newPeriod = channelData->period;
                        newPeriod += effectNibble2;
                        if (newPeriod > 907) newPeriod = 907;
                        channelData->period = newPeriod;
                        setChannelPeriod(channel, newPeriod);
                        break;
                    case 4:  // set vibrato waveform
                        fx = channelData->fx[3];
                        fx &= ~0x0f;
                        fx |= effectNibble2;
                        channelData->fx[3] = fx;
                        break;
                    case 5:  // set finetune value
                        // Applies to the channel's current sample, which a sample number
                        // on this row has already selected.
                        s_spuInstrumentData[channelData->sampleID].finetune = effectNibble2;
                        break;
                    case 6:  // loop pattern
                        if (effectNibble2 == 0) {
                            MOD_LoopStart = MOD_CurrentRow;
                        } else if (loop < 0) {
                            // There is a single loop count, so the row's first E6x is the one that counts.
                            if (MOD_LoopCount == 0) {
                                MOD_LoopCount = effectNibble2;
                            } else {
                                MOD_LoopCount--;
                            }
                            loop = MOD_LoopCount != 0;
                        }
                        break;
                    case 7:  // set tremolo waveform
                        fx = channelData->fx[3];
                        fx &= ~0xf0;
                        fx |= effectNibble2 << 4;
                        channelData->fx[3] = fx;
                        break;
                    case 9:  // retrigger sample
                        // Like ProTracker, a row without a note retriggers on tick 0 too. With a note,
                        // the note itself is the tick 0 trigger. Later ticks are in MOD_UpdateEffect.
                        if (effectNibble2 && (period == 0)) {
                            SPUKeyOnInstrument(channel, channelData->sampleID);
                            channelData->keyOns++;
                        }
                        break;
                    case 10:  // fine volume up
                        volume = channelData->volume;
                        volume += effectNibble2;
                        if (volume > 63) volume = 63;
                        channelData->volume = volume;
                        setChannelVolume(channel, volume);
                        break;
                    case 11:  // fine volume down
                        volume = channelData->volume;
                        volume -= effectNibble2;
                        if (volume < 0) volume = 0;
                        channelData->volume = volume;
                        setChannelVolume(channel, volume);
                        break;
                    case 12:  // cut sample, the later ticks are in MOD_UpdateEffect
                        if (effectNibble2 != 0) break;
                        channelData->volume = 0;
                        SPUSetVoiceVolume(channel, 0, 0);
                        break;
                    case 14:  // delay pattern
                        MOD_PatternDelay = effectNibble2;
                        break;
                }
                break;
            case 15:  // set speed
                // the original code here is very wrong with regards to
                // how to interpret the command; also it was very opinionated
                // about using timer1 for its clock source
                if (effectNibble23 == 0) break;
                if (effectNibble23 < 32) {
                    MOD_Speed = effectNibble23;
                } else {
                    MOD_SetBPM(effectNibble23);
                }
                break;
        }

        rowPointer += 4;
    }
    return loop > 0;
}

void MOD_Poll() {
    // the original code is getting the delay pattern wrong here, and
    // isn't processing them as actual line delays, rather as a sort
    // of ticks delay, and was basically going too fast
    uint8_t newPatternDelay = MOD_PatternDelay;
    if (++MOD_Tick < MOD_Speed) {
        MOD_UpdateEffect();
    } else {
        MOD_Tick = 0;
        if (newPatternDelay-- == 0) {
            int loop = MOD_UpdateRow();
            newPatternDelay = MOD_PatternDelay;
            // I don't think the original code was handling this properly...
            if (loop && !MOD_ChangeRowNextTick && !MOD_ChangeOrderNextTick) {
                MOD_CurrentRow = MOD_LoopStart;
            } else if (++MOD_CurrentRow >= 64 || MOD_ChangeRowNextTick) {
                MOD_CurrentRow = 0;
                MOD_LoopStart = 0;
                MOD_LoopCount = 0;
                if (++MOD_CurrentOrder >= MOD_SongLength) {
                    MOD_CurrentOrder = 0;
                }
                MOD_CurrentPattern = MOD_ModuleData[MOD_CurrentOrder];
            }
        } else {
            MOD_UpdateEffect();
        }
    }
    MOD_PatternDelay = newPatternDelay;
}

static void playNote(unsigned channel, unsigned sampleID, unsigned note, int volume, uint32_t masterVolume) {
    if (volume < 0) volume = 0;
    if (volume > 63) volume = 63;
    struct SPUChannelData* const channelData = &s_channelData[channel];
    channelData->samplePos = 0;
    volume = ((volume << 8) * masterVolume) >> 16;
    SPU_VOICES[channel].volumeLeft = volume;
    SPU_VOICES[channel].volumeRight = volume;
    SPUSetStartAddress(channel, SPUInstrumentAddress(sampleID, channelData->samplePos));
    SPUKeyOnInstrument(channel, sampleID);
    setNote(channelData, sampleID, note);
    int32_t newPeriod = channelData->period = MOD_PeriodTable[channelData->note];
    setChannelPeriod(channel, newPeriod);
}

void MOD_PlayNote(unsigned channel, unsigned sampleID, unsigned note, int16_t volume) {
    playNote(channel, sampleID, note, volume, s_masterVolume);
}

void MOD_PlaySoundEffect(unsigned channel, unsigned sampleID, unsigned note, int16_t volume) {
    playNote(channel, sampleID, note, volume, 16384);
}

void MOD_SetMusicVolume(uint32_t musicVolume) {
    s_masterVolume = musicVolume;
    for (unsigned channel = 0; channel < MOD_Channels; channel++) {
        setChannelVolume(channel, s_channelData[channel].volume);
    }
}

unsigned MOD_GetChannelVolume(unsigned channel) { return s_channelData[channel].volume; }

unsigned MOD_GetChannelKeyOns(unsigned channel) { return s_channelData[channel].keyOns; }
