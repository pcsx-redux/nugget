--   Copyright (C) 2022 PCSX-Redux authors
--
--   This program is free software; you can redistribute it and/or modify
--   it under the terms of the GNU General Public License as published by
--   the Free Software Foundation; either version 2 of the License, or
--   (at your option) any later version.
--
--   This program is distributed in the hope that it will be useful,
--   but WITHOUT ANY WARRANTY; without even the implied warranty of
--   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
--   GNU General Public License for more details.
--
--   You should have received a copy of the GNU General Public License
--   along with this program; if not, write to the
--   Free Software Foundation, Inc.,
--   51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

-- This script creates a test ISO image for the CDROM unit tests.
--
-- The data track boots the retail monitor (monitor/hosts/retail), so a
-- console that boots burned discs can load the tests over SIO1. BOOT_EXE
-- overrides the boot executable. If an iso is mounted, its license sectors
-- are copied; otherwise the disc carries none.

local ffi = require 'ffi'
local bit = require 'bit'
local scriptDir = debug.getinfo(1, 'S').source:match '^@(.*[/\\])' or './'
local bootPath = os.getenv 'BOOT_EXE' or (scriptDir .. '../../../monitor/hosts/retail/monitor-retail.ps-exe')
local bootFile = Support.File.open(bootPath)
if bootFile:failed() then error('cannot open boot executable ' .. bootPath) end
local licenseFile
local disc = PCSX.getCurrentIso()
if disc and not disc:failed() then licenseFile = disc:open(0, 2352 * 16, 'RAW') end
-- Without a mounted iso the license sectors are blank Form 1 sectors.
if not licenseFile then
    local blank = Support.NewLuaBuffer(2336 * 16)
    ffi.fill(blank.data, 2336 * 16)
    licenseFile = Support.File.buffer()
    licenseFile:writeAt(blank, 0)
end
local iso = PCSX.isoBuilder(Support.File.open('test.bin', 'TRUNCATE'))
iso:writeLicense(licenseFile)

local b = Support.NewLuaBuffer(2352)
ffi.fill(b.data, 2352)
b:resize(2048)

local pvd = Support.File.buffer()
pvd:writeAt(b, 0)
pvd:writeU8At(1, 0)
pvd:writeAt('CD001', 1)
pvd:writeU8At(1, 6)
pvd:writeU32At(1, 132)
pvd:writeU32At(17, 140)
pvd:writeU8At(34, 156)
pvd:writeU32At(18, 158)
pvd:writeU32At(2048, 166)
pvd:writeU8At(2, 181)
pvd:writeU8At(1, 188)

local pt = Support.File.buffer()
pt:writeAt(b, 0)
pt:writeU8At(1, 0)
pt:writeU8At(18, 2)
pt:writeU8At(1, 6)

local root = Support.File.buffer()
root:writeAt(b, 0)
root:writeU8At(42, 0)
root:writeU32At(19, 2)
root:writeU32At(bootFile:size(), 10)
root:writeU8At(9, 32)
root:writeAt('PSX.EXE;1', 33)

pvd:read(b)
iso:writeSector(b:cast 'uint8_t *', 2048)
pt:read(b)
iso:writeSector(b:cast 'uint8_t *', 2048)
root:read(b)
iso:writeSector(b:cast 'uint8_t *', 2048)

local count = 19
while not bootFile:eof() do
    ffi.fill(b.data, 2048)
    bootFile:read(b)
    iso:writeSector(b:cast 'uint8_t *', 2048)
    count = count + 1
end

-- EDC/ECC test arms, LBA 100000 to 100103, inside the counter filler. Besides
-- edc-probe, only cdlReadN2xDMAOverread800 reads here, at the start of arm B,
-- whose sectors are all valid: it needs a known nonzero byte 7F8h.
-- Each arm is 8 sectors, 16 apart: the 7 at
-- arm+0, +1 and +3 to +7 are good Mode 2 Form 1 sectors, the one at arm+2 is
-- the BAD sector, and arm+8 to +15 stay counter fillers. A ReadN from the arm
-- start shows whether the drive reads on past the BAD sector, skips it,
-- stalls or retries. Every arm sector carries the pattern of edcPattern
-- below: its LBA little-endian in the first 4 bytes, then a function of LBA
-- and offset, so a reader can tell which sector it was handed. "Stale" means
-- the EDC/ECC computed for the original payload, before the damage. Mode 2
-- ECC is computed with a zeroed header, so neither EDC nor ECC covers the
-- header MSF.
--
--   arm  LBAs           BAD sector (arm+2)
--   A    100000-100007  Form 1, data byte 0x400 xored with 0xff, EDC+ECC stale
--                       (one symbol error, P/Q can correct it)
--   B    100016-100023  Form 1, alternate pattern (offsets 4+ xored with 0xa5),
--                       EDC+ECC recomputed: valid but different, a control
--   C    100032-100039  Form 1, EDC xored with 0xffffffff, ECC recomputed over
--                       the broken EDC: ECC consistent, EDC fails
--   D    100048-100055  Form 1, 256 data bytes at 4, 12, ... 2044 xored with
--                       0xff, EDC+ECC stale (beyond P/Q reach)
--   E    100064-100071  Form 2 data (submode 0x28), EDC xored with 0xffffffff
--   F    100080-100087  Form 2 data (submode 0x28), EDC 0: a control
--   G    100096-100103  Form 1, header MSF of LBA+4500 (one minute on), EDC and
--                       ECC computed (they do not cover the header)
local armStart = 100000
local armStride = 16
local armNames = { 'A', 'B', 'C', 'D', 'E', 'F', 'G' }

local function edcPattern(lba, k, alt)
    if k < 4 then return bit.band(bit.rshift(lba, 8 * k), 0xff) end
    local v = bit.band(k * 0x9d + lba * 0x3b + bit.rshift(k, 8) * 0x11, 0xff)
    if alt then v = bit.bxor(v, 0xa5) end
    return v
end

local eccF, eccB, edcLut = {}, {}, {}
for i = 0, 255 do
    local j = bit.band(bit.bxor(bit.lshift(i, 1), bit.band(i, 0x80) ~= 0 and 0x11d or 0), 0xff)
    eccF[i] = j
    eccB[bit.bxor(i, j)] = i
    local e = i
    for _ = 1, 8 do
        e = bit.bxor(bit.rshift(e, 1), bit.band(e, 1) ~= 0 and 0xd8018001 or 0)
    end
    edcLut[i] = e
end

local raw = Support.NewLuaBuffer(2352)

local function edcOf(from, len)
    local e = 0
    for n = from, from + len - 1 do
        e = bit.bxor(bit.rshift(e, 8), edcLut[bit.band(bit.bxor(e, raw[n]), 0xff)])
    end
    return e
end

local function putU32(at, v)
    for n = 0, 3 do raw[at + n] = bit.band(bit.rshift(v, 8 * n), 0xff) end
end

-- ECMA-130 P and Q over raw[12..], header zeroed as Mode 2 wants.
local function eccBlock(majorCount, minorCount, majorMult, minorInc, dest)
    local size = majorCount * minorCount
    for major = 0, majorCount - 1 do
        local index = bit.rshift(major, 1) * majorMult + bit.band(major, 1)
        local a, b2 = 0, 0
        for _ = 1, minorCount do
            local t = raw[12 + index]
            index = index + minorInc
            if index >= size then index = index - size end
            a = eccF[bit.bxor(a, t)]
            b2 = bit.bxor(b2, t)
        end
        a = eccB[bit.bxor(eccF[a], b2)]
        raw[dest + major] = a
        raw[dest + major + majorCount] = bit.bxor(a, b2)
    end
end

local function computeECC()
    local h = { raw[12], raw[13], raw[14], raw[15] }
    for n = 12, 15 do raw[n] = 0 end
    eccBlock(86, 24, 2, 86, 2076)
    eccBlock(52, 43, 86, 88, 2248)
    for n = 0, 3 do raw[12 + n] = h[n + 1] end
end

local function toBCD(v) return math.floor(v / 10) * 16 + v % 10 end

-- A whole 2352-byte frame for `lba` with the arm pattern; EDC (and ECC for
-- Form 1) computed. `headerLBA` overrides the address in the header.
local function buildFrame(lba, form2, alt, headerLBA)
    ffi.fill(raw.data, 2352)
    raw[0] = 0
    for n = 1, 10 do raw[n] = 0xff end
    local msf = (headerLBA or lba) + 150
    raw[12] = toBCD(math.floor(msf / 4500))
    raw[13] = toBCD(math.floor(msf / 75) % 60)
    raw[14] = toBCD(msf % 75)
    raw[15] = 2
    local sm = form2 and 0x28 or 0x08
    raw[18], raw[22] = sm, sm
    local len = form2 and 2324 or 2048
    for k = 0, len - 1 do raw[24 + k] = edcPattern(lba, k, alt) end
    putU32(24 + len, edcOf(16, 8 + len))
    if not form2 then computeECC() end
end

local function writeArmSector(i)
    local arm = math.floor((i - armStart) / armStride) + 1
    local pos = (i - armStart) % armStride
    local name = armNames[arm]
    if pos ~= 2 then
        for k = 0, 2047 do raw[k] = edcPattern(i, k) end
        iso:writeSector(raw:cast 'uint8_t *', 2048)
        return
    end
    if name == 'A' then
        buildFrame(i)
        raw[24 + 0x400] = bit.bxor(raw[24 + 0x400], 0xff)
    elseif name == 'B' then
        buildFrame(i, false, true)
    elseif name == 'C' then
        buildFrame(i)
        for n = 2072, 2075 do raw[n] = bit.bxor(raw[n], 0xff) end
        computeECC()
    elseif name == 'D' then
        buildFrame(i)
        for n = 0, 255 do raw[24 + 4 + 8 * n] = bit.bxor(raw[24 + 4 + 8 * n], 0xff) end
    elseif name == 'E' then
        buildFrame(i, true)
        for n = 2348, 2351 do raw[n] = bit.bxor(raw[n], 0xff) end
    elseif name == 'F' then
        buildFrame(i, true)
        for n = 2348, 2351 do raw[n] = 0 end
    elseif name == 'G' then
        buildFrame(i, false, false, i + 4500)
    end
    iso:writeSector(raw:cast 'uint8_t *', 2352, 'RAW')
end

local function isArmSector(i)
    if i < armStart or i >= armStart + armStride * #armNames then return false end
    return (i - armStart) % armStride < 8
end

ffi.fill(b.data, 2048)
for i = count, 30 * 60 * 75 - 1 do
    if isArmSector(i) then
        writeArmSector(i)
    else
        b[0] = bit.band(i, 0xff)
        b[1] = bit.band(bit.rshift(i, 8), 0xff)
        b[2] = bit.band(bit.rshift(i, 16), 0xff)
        iso:writeSector(b:cast 'uint8_t *', 2048)
    end
end

local function generateToneSample(frequency, sampleRate, t)
    return math.sin(2 * math.pi * frequency * t / sampleRate)
end

-- XA region, LBA 135000 to 179999. Strides are the ones a game would use at
-- double speed. Every sector not listed below is a Form 1 data sector
-- carrying its LBA in its first 3 bytes, like the rest of the data track.
-- ADPCM sectors carry their LBA and 'X' in the first 4 bytes of the unused
-- 0x14-byte tail, so a raw read can tell which one it got. The last sector of
-- every stream has EOR and EOF set, unless the stream says otherwise.
--
--   LBA     sectors  stride  file ch  coding  tone Hz      what
--   135000  3200     16      1   0-7  0x00    300+100*ch   8 channels, slots 0-7 of each 16
--   138216  3200     16      1   0    0x00    1000         two files on the same channel,
--                    16      2   0    0x00    1500           file 2 in slot 8
--   141432  1600     8       1   8    0x01    440 / 660    stereo 37.8 kHz 4-bit
--   143048  3200     32      1   9    0x04    500          mono 18.9 kHz 4-bit
--   146264  1600     16      1   10   0x05    440 / 660    stereo 18.9 kHz 4-bit
--   147880  1600     8       1   11   0x10    700          mono 37.8 kHz 8-bit
--   149496  800      4       1   12   0x11    440 / 660    stereo 37.8 kHz 8-bit
--   150312  1600     16      1   13   0x14    800          mono 18.9 kHz 8-bit
--   151928  800      8       1   14   0x15    440 / 660    stereo 18.9 kHz 8-bit
--   152744  3200     16      1   0    0x00    1200         slot 0: audio, submode 0x64
--                    16      1   1    0x00    1300         slot 8: audio without RT, 0x24
--                    16      1   0    -       -            slot 4: Form 2 data, 0x28
--                    16      1   ff   0x00    1400         slot 12: audio on channel 0xff
--   155960  800      16      1   3    0x00    900          EOF alone on audio sector 24,
--                                                          EOR alone on 34, both on 49
-- Stereo streams put the first frequency on the left and the second on the right.

local xaStart = 30 * 60 * 75
local xaEnd = 40 * 60 * 75
local plan = {}

local function newStream(file, channel, coding, freqL, freqR)
    local stream = {
        file = file,
        channel = channel,
        coding = coding,
        stereo = bit.band(coding, 0x01) ~= 0,
        rate = bit.band(coding, 0x04) ~= 0 and 18900 or 37800,
        mode = bit.band(coding, 0x10) ~= 0 and 'XAEightBits' or 'XAFourBits',
        freqL = freqL,
        freqR = freqR or freqL,
        t = 0,
        encoder = PCSX.Adpcm.NewEncoder(),
    }
    stream.encoder:reset 'XA'
    return stream
end

local function place(lba, entry)
    if lba < xaStart or lba >= xaEnd then error('XA plan outside its region: ' .. lba) end
    if plan[lba] then error('XA plan collision at ' .. lba) end
    plan[lba] = entry
end

-- Places `count` audio sectors of `stream` from `lba`, `stride` apart.
-- Returns the LBA just past the last group.
local function placeStream(stream, lba, stride, count, submode, overrides)
    for i = 0, count - 1 do
        local sm = submode or 0x64
        if overrides and overrides[i] then
            sm = bit.bor(sm, overrides[i])
        elseif not overrides and i == count - 1 then
            sm = bit.bor(sm, 0x81)
        end
        place(lba + i * stride, { stream = stream, submode = sm })
    end
    return lba + count * stride
end

local lba = xaStart
local gap = 16
local groups = 200

for ch = 0, 7 do
    placeStream(newStream(1, ch, 0x00, 300 + 100 * ch), lba + ch, 16, groups)
end
lba = lba + 16 * groups + gap

placeStream(newStream(1, 0, 0x00, 1000), lba, 16, groups)
placeStream(newStream(2, 0, 0x00, 1500), lba + 8, 16, groups)
lba = lba + 16 * groups + gap

local formats = {
    { ch = 8, coding = 0x01, stride = 8, count = 200, f = { 440, 660 } },
    { ch = 9, coding = 0x04, stride = 32, count = 100, f = { 500 } },
    { ch = 10, coding = 0x05, stride = 16, count = 100, f = { 440, 660 } },
    { ch = 11, coding = 0x10, stride = 8, count = 200, f = { 700 } },
    { ch = 12, coding = 0x11, stride = 4, count = 200, f = { 440, 660 } },
    { ch = 13, coding = 0x14, stride = 16, count = 100, f = { 800 } },
    { ch = 14, coding = 0x15, stride = 8, count = 100, f = { 440, 660 } },
}
for _, f in ipairs(formats) do
    lba = placeStream(newStream(1, f.ch, f.coding, f.f[1], f.f[2]), lba, f.stride, f.count) + gap
end

placeStream(newStream(1, 0, 0x00, 1200), lba, 16, groups)
placeStream(newStream(1, 1, 0x00, 1300), lba + 8, 16, groups, 0x24)
placeStream(newStream(1, 0xff, 0x00, 1400), lba + 12, 16, groups)
for i = 0, groups - 1 do
    place(lba + 4 + i * 16, { form2data = true })
end
lba = lba + 16 * groups + gap

placeStream(newStream(1, 3, 0x00, 900), lba, 16, 50, nil, { [24] = 0x80, [34] = 0x01, [49] = 0x81 })

local xa = Support.NewLuaBuffer(2336)
local samples = ffi.new('int16_t[?]', 224 * 18)

local function fillSubheader(file, channel, submode, coding)
    xa[0], xa[1], xa[2], xa[3] = file, channel, submode, coding
    xa[4], xa[5], xa[6], xa[7] = file, channel, submode, coding
end

local function stampLBA(offset, i, marker)
    xa[offset + 0] = bit.band(i, 0xff)
    xa[offset + 1] = bit.band(bit.rshift(i, 8), 0xff)
    xa[offset + 2] = bit.band(bit.rshift(i, 16), 0xff)
    xa[offset + 3] = string.byte(marker)
end

local function writeAudioSector(i, entry)
    local s = entry.stream
    ffi.fill(xa.data, 2336)
    fillSubheader(s.file, s.channel, entry.submode, s.coding)
    -- One XA block holds 224 16-bit values for 4-bit, 112 for 8-bit;
    -- stereo interleaves left and right within those.
    local perBlock = s.mode == 'XAFourBits' and 224 or 112
    local frames = s.stereo and perBlock / 2 or perBlock
    for n = 0, 18 * frames - 1 do
        if s.stereo then
            samples[n * 2 + 0] = 25000 * generateToneSample(s.freqL, s.rate, s.t)
            samples[n * 2 + 1] = 25000 * generateToneSample(s.freqR, s.rate, s.t)
        else
            samples[n] = 25000 * generateToneSample(s.freqL, s.rate, s.t)
        end
        s.t = s.t + 1
    end
    for blk = 0, 17 do
        s.encoder:processXABlock(samples + perBlock * blk, xa:cast 'uint8_t *' + 8 + 128 * blk, s.mode,
                                 s.stereo and 2 or 1)
    end
    stampLBA(8 + 0x900, i, 'X')
    iso:writeSector(xa:cast 'uint8_t *', 2336, 'M2_RAW')
end

local function writeForm2DataSector(i)
    ffi.fill(xa.data, 2336)
    fillSubheader(1, 0, 0x28, 0)
    stampLBA(8, i, 'D')
    iso:writeSector(xa:cast 'uint8_t *', 2336, 'M2_RAW')
end

for i = xaStart, xaEnd - 1 do
    local entry = plan[i]
    if entry and entry.stream then
        writeAudioSector(i, entry)
    elseif entry and entry.form2data then
        writeForm2DataSector(i)
    else
        b[0] = bit.band(i, 0xff)
        b[1] = bit.band(bit.rshift(i, 8), 0xff)
        b[2] = bit.band(bit.rshift(i, 16), 0xff)
        iso:writeSector(b:cast 'uint8_t *', 2048)
    end
end

for i = 40 * 60 * 75, 70 * 60 * 75 - 1 do
    b[0] = bit.band(i, 0xff)
    b[1] = bit.band(bit.rshift(i, 8), 0xff)
    b[2] = bit.band(bit.rshift(i, 16), 0xff)
    iso:writeSector(b:cast 'uint8_t *', 2048)
end

b:resize(2352)
for i = 0, 588 - 1 do
    local s = 25000 * generateToneSample(450, 44100, i)
    b[i * 4 + 0] = bit.band(s, 0xff)
    b[i * 4 + 1] = bit.band(bit.rshift(s, 8), 0xff)
    b[i * 4 + 2] = b[i * 4 + 0]
    b[i * 4 + 3] = b[i * 4 + 1]
end
local audioTrack
audioTrack = Support.File.open('test-t2.bin', 'TRUNCATE')
for i = 1, 75 * 5 do
    audioTrack:write(b)
end
audioTrack:close()
audioTrack = Support.File.open('test-t3.bin', 'TRUNCATE')
for i = 1, 75 * 5 + 15 do
    audioTrack:write(b)
end
audioTrack:close()
audioTrack = Support.File.open('test-t4.bin', 'TRUNCATE')
for i = 1, 75 * 5 + 15 do
    audioTrack:write(b)
end
audioTrack:close()
audioTrack = Support.File.open('test-t5.bin', 'TRUNCATE')
for i = 1, 75 * 5 + 15 do
    audioTrack:write(b)
end
audioTrack:close()
audioTrack = Support.File.open('test-t6.bin', 'TRUNCATE')
for i = 1, 75 * 5 + 15 do
    audioTrack:write(b)
end
audioTrack:close()

local cue = Support.File.open('test.cue', 'TRUNCATE')
cue:write [[
FILE "test.bin" BINARY
  TRACK 01 MODE2/2352
    INDEX 01 00:00:00
FILE "test-t2.bin" BINARY
  TRACK 02 AUDIO
    INDEX 01 00:00:00
FILE "test-t3.bin" BINARY
  TRACK 03 AUDIO
    INDEX 01 00:00:00
FILE "test-t4.bin" BINARY
  TRACK 04 AUDIO
    INDEX 00 00:00:00
    INDEX 01 00:02:00
FILE "test-t5.bin" BINARY
  TRACK 05 AUDIO
    INDEX 00 00:00:00
    INDEX 01 00:02:45
FILE "test-t6.bin" BINARY
  TRACK 06 AUDIO
    INDEX 00 00:00:00
    INDEX 01 00:02:00
]]

for i = 7, 25 do
    audioTrack = Support.File.open(string.format('test-t%d.bin', i), 'TRUNCATE')
    for j = 1, 75 * 5 + 15 do
        audioTrack:write(b)
    end
    audioTrack:close()
    cue:write(string.format('FILE "test-t%d.bin" BINARY\n', i))
    cue:write(string.format('  TRACK %02d AUDIO\n', i))
    cue:write '    INDEX 01 00:02:00\n'
end
cue:close()

PCSX.quit()
