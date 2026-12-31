-- Builds the disc the tests/psyqo/cdrom test reads, and mounts it.
--
-- The data track carries, in its root directory, a zero-byte file, a file of
-- several sectors, a file whose name is longer than the parser's name field,
-- and a directory holding enough files to span more than one sector. The cue
-- adds twelve audio tracks after the data track, so the disc has more than ten
-- tracks. Everything is written to unique temporary paths, so two runs in
-- parallel do not share files.

local ffi = require 'ffi'

local base = os.tmpname()
os.remove(base)
local binPath = base .. '.bin'
local cuePath = base .. '.cue'

-- A File holding `size` bytes, the first set to `mark`, the rest zero.
local function makeContent(size, mark)
    local file = Support.File.buffer()
    if size > 0 then
        local buf = Support.NewLuaBuffer(size)
        ffi.fill(buf.data, size)
        if mark then buf[0] = mark end
        file:writeAt(buf, 0)
    end
    return file
end

local iso = PCSX.isoBuilder(Support.File.open(binPath, 'TRUNCATE'))
local root = iso:createRoot(1)

iso:createFile(root, 'ZERO.BIN', makeContent(0))
iso:createFile(root, 'BIG.BIN', makeContent(5000, 0xb1))
iso:createFile(root, 'LONG_FILENAME_1234567890.DAT', makeContent(100, 0x77))

-- Reserve four sectors and fill the directory well past one sector, so a
-- lookup there has to read beyond the first sector.
local data = iso:createDir(root, 'DATA', 4)
for i = 0, 79 do
    iso:createFile(data, string.format('F%02d.BIN', i), makeContent(16, i))
end

iso:close()

-- Twelve audio tracks after the data track: thirteen tracks total.
-- Each file is closed, which waits for its writes: a track that is not all there yet when the disc
-- is mounted comes out short.
local silence = Support.NewLuaBuffer(2352)
ffi.fill(silence.data, 2352)

local cue = Support.File.open(cuePath, 'TRUNCATE')
cue:write('FILE "' .. binPath .. '" BINARY\n')
cue:write '  TRACK 01 MODE2/2352\n'
cue:write '    INDEX 01 00:00:00\n'
for track = 2, 13 do
    local audioPath = string.format('%s-t%d.bin', base, track)
    local audio = Support.File.open(audioPath, 'TRUNCATE')
    for _ = 1, 150 do audio:write(silence) end
    audio:close()
    cue:write('FILE "' .. audioPath .. '" BINARY\n')
    cue:write(string.format('  TRACK %02d AUDIO\n', track))
    cue:write '    INDEX 01 00:00:00\n'
end
cue:close()

PCSX.CDRom.setIso(cuePath)
