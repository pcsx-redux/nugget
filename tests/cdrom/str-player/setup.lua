-- Mounts a disc with a MOVIE.STR of 6 MB, which holds zeroes: the player takes
-- each sector off the drive and finds no video in it.
local ffi = require 'ffi'

local size = 3000 * 2048
local zeroes = Support.NewLuaBuffer(size)
ffi.fill(zeroes.data, size)
local movie = Support.File.buffer()
movie:writeAt(zeroes, 0)

local out = Support.File.buffer()
local builder = PCSX.isoBuilder(out)
builder:writeLicense()
local root = builder:createRoot(1)
builder:createFile(root, 'MOVIE.STR', movie)
builder:close()
out:rSeek(0)
PCSX.CDRom.setIso(PCSX.openIso(out))
