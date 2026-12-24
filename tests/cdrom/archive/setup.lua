-- Packs five files with mkarchive.lua and mounts a disc holding the archive.
-- archive.cpp makes the same files to compare them with what it reads.
local ffi = require 'ffi'
local bit = require 'bit'

dofile('psyqo-paths/tools/mkarchive.lua')

local function newRandom()
    local state = 0x12345678
    return function()
        state = bit.bxor(state, bit.lshift(state, 13))
        state = bit.bxor(state, bit.rshift(state, 17))
        state = bit.bxor(state, bit.lshift(state, 5))
        return bit.band(bit.rshift(state, 8), 0xff)
    end
end

-- `runs` bytes made of short runs of a letter, then `noise` random bytes.
local function write(path, runs, noise)
    local data = Support.NewLuaBuffer(runs + noise)
    local random = newRandom()
    local i = 0
    while i < runs do
        local r = random()
        for _ = 0, bit.band(r, 7) do
            if i < runs then
                data[i] = 0x61 + bit.rshift(r, 4)
                i = i + 1
            end
        end
    end
    for j = runs, runs + noise - 1 do data[j] = random() end
    local file = Support.File.open(path, 'TRUNCATE')
    file:write(data)
    file:close()
end

local base = os.tmpname()
local names = { 'runs', 'noise', 'mixed', 'margin', 'number' }
write(base .. 'runs', 60000, 0)
write(base .. 'noise', 0, 65536)
write(base .. 'mixed', 40000, 8000)
write(base .. 'margin', 14000, 40000)
write(base .. 'number', 3000, 0)

local archive = Support.File.buffer()
mkarchive({
    files = {
        { path = base .. 'runs', hash = Support.extra.djbHash('runs') },
        { path = base .. 'noise', hash = Support.extra.djbHash('noise') },
        { path = base .. 'mixed', hash = Support.extra.djbHash('mixed') },
        { path = base .. 'margin', hash = Support.extra.djbHash('margin') },
        { path = base .. 'number', hash = 5 },
    },
}, archive)
for _, name in ipairs(names) do os.remove(base .. name) end
os.remove(base)

local out = Support.File.buffer()
local builder = PCSX.isoBuilder(out)
builder:writeLicense()
local root = builder:createRoot(1)
builder:createFile(root, 'TEST.ARC', archive)
builder:close()
out:rSeek(0)
PCSX.CDRom.setIso(PCSX.openIso(out))
