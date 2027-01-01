-- A disc to read: a data track, and an audio track to play.
local ffi = require 'ffi'

local base = os.tmpname()
os.remove(base)
local binPath = base .. '.bin'
local cuePath = base .. '.cue'

local size = 5000 * 2048
local data = Support.NewLuaBuffer(size)
for i = 0, size - 1, 512 do data[i] = (i / 2048) % 251 end
local file = Support.File.buffer()
file:writeAt(data, 0)

local builder = PCSX.isoBuilder(Support.File.open(binPath, 'TRUNCATE'))
builder:writeLicense()
local root = builder:createRoot(1)
builder:createFile(root, 'DATA.BIN', file)
builder:close()

local silence = Support.NewLuaBuffer(2352)
ffi.fill(silence.data, 2352)
local audio = Support.File.open(base .. '-t2.bin', 'TRUNCATE')
for _ = 1, 750 do audio:write(silence) end
-- Closing waits for the writes. Without that, the disc can be mounted before they are done.
audio:close()

local cue = Support.File.open(cuePath, 'TRUNCATE')
cue:write('FILE "' .. binPath .. '" BINARY\n')
cue:write '  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n'
cue:write('FILE "' .. base .. '-t2.bin" BINARY\n')
cue:write '  TRACK 02 AUDIO\n    INDEX 01 00:00:00\n'
cue:close()
PCSX.CDRom.setIso(cuePath)
