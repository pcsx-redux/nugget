-- Builds the disc for the cd-conformance and cd-boot tests, and mounts it.
--
--   dofile('tests/bios/cd-conformance/make-disc.lua')(variant)
--
-- The sectors are laid out by hand, since the point is a disc at the limits of
-- what the kernel's file system reads:
--   - the root holds 42 records, and the kernel reads 40. RECnn.DAT is record
--     nn, counted from 1, "." and ".." included.
--   - the path table holds 48 directories, and the kernel reads 44.
--     \N\O\P\DIRnn is entry nn, the root being entry 1, and each holds a file
--     F.DAT.
--   - \DATABASE and \DATABASE\STAGE hold names of up to 14 characters.
--   - \AAAAAAAA\BBBBBBBB\CCCCCCCC\DDDDDDDD.EEE has a path of 40 characters
--     without its version, which is what the 8.3 limits allow at that depth.
--   - \EXE holds 40 records, the last with a name of 31 characters.
-- The first word of every data file is its first sector number.
--
-- The variant selects the SYSTEM.CNF, and whether there is one; see below. The
-- boot program is ../cd-boot, which has to be built.

local ffi = require 'ffi'

local NL = '\r\n'
local variants = {
    full = 'BOOT = cdrom:\\BOOT.EXE;1' .. NL .. 'TCB = 5' .. NL .. 'EVENT = 12' .. NL .. 'STACK = 801FFE00' .. NL,
    boot = 'BOOT = cdrom:\\BOOT.EXE;1' .. NL,
    tcb = 'BOOT = cdrom:\\BOOT.EXE;1' .. NL .. 'TCB = 5' .. NL,
    event = 'BOOT = cdrom:\\BOOT.EXE;1' .. NL .. 'EVENT = 12' .. NL,
    stack = 'BOOT = cdrom:\\BOOT.EXE;1' .. NL .. 'STACK = 801FFE00' .. NL,
    noboot = 'TCB = 5' .. NL .. 'EVENT = 12' .. NL .. 'STACK = 801FFE00' .. NL,
    blank = 'TCB = ' .. NL .. 'EVENT = ' .. NL .. 'STACK = ' .. NL .. 'BOOT = cdrom:\\BOOT.EXE;1' .. NL,
    junk = 'BOOT = cdrom:\\BOOT.EXE;1' .. NL .. 'EVENT = x' .. NL .. 'TCB =',
    args = 'BOOT = cdrom:\\EXE\\MAIN.EXE;1 one two' .. NL .. 'TCB = 5' .. NL .. 'EVENT = 12' .. NL .. 'STACK = 801FFE00' ..
        NL,
    loadexec = 'BOOT = cdrom:\\BOOT.EXE;1 loadexec' .. NL .. 'TCB = 5' .. NL .. 'EVENT = 12' .. NL .. 'STACK = 801FFE00' ..
        NL,
    none = false,
}

-- Longer than the 2048 bytes the kernel reads, which end in the middle of a
-- number, with a "=" before it and without one.
local function cut(line)
    local start = 'BOOT = cdrom:\\BOOT.EXE;1' .. NL .. 'TCB = 5' .. NL .. 'STACK = 801FFE00' .. NL
    return start .. string.rep('X', 2048 - #start - #NL - #line + 1) .. NL .. line .. NL
end
variants.long = cut('EVENT = 123')
variants.noequal = cut('EVENT 123')

local function le16(v) return string.char(v % 256, math.floor(v / 256) % 256) end
local function le32(v) return le16(v % 65536) .. le16(math.floor(v / 65536)) end
local function be16(v) return string.char(math.floor(v / 256) % 256, v % 256) end
local function be32(v) return be16(math.floor(v / 65536)) .. be16(v % 65536) end
local function pad(s, size, fill) return s .. string.rep(fill or '\0', size - #s) end

-- A ps-exe of `textSize` bytes at 801A0000h. It stores a0, a1, sp and gp at
-- 100h, 104h, 108h and 10Ch from its start and returns. The rest is A5h.
local function childExe(textSize)
    local code = {
        0x3c08801a, -- lui  $t0, 0x801a
        0xad040100, -- sw   $a0, 0x100($t0)
        0xad050104, -- sw   $a1, 0x104($t0)
        0xad1d0108, -- sw   $sp, 0x108($t0)
        0xad1c010c, -- sw   $gp, 0x10c($t0)
        0x03e00008, -- jr   $ra
        0x00000000, -- nop
    }
    local text = ''
    for _, word in ipairs(code) do text = text .. le32(word) end
    local header = 'PS-X EXE' .. string.rep('\0', 8) .. le32(0x801a0000) .. le32(0x12345678) .. le32(0x801a0000) ..
                       le32(textSize) .. string.rep('\0', 16) .. le32(0x801ffff0) .. le32(0) ..
                       string.rep('\0', 20) .. 'cd-conformance'
    return pad(header, 2048) .. pad(text, 2048, '\xa5')
end

local function readFile(path)
    local file = Support.File.open(path)
    if file:failed() then error('cannot open ' .. path) end
    local size = tonumber(file:size())
    local data = ffi.string(file:read(size).data, size)
    file:close()
    return data
end

local function dir(name, ...)
    local d = { name = name, isDir = true, children = { ... } }
    for _, child in ipairs(d.children) do child.parent = d end
    return d
end
local function file(name, size, data) return { name = name, size = size or 100, data = data } end

-- Returns a File holding the image, 2352 bytes per sector.
local function build(cnf, databaseName, identifier)
    local bootData = readFile 'tests/bios/cd-boot/cd-boot.ps-exe'
    local many = {}
    local p = dir 'P'
    local exe = dir('EXE', file('MAIN.EXE;1', 0, bootData))
    for number = 4, 39 do table.insert(exe.children, file(string.format('EXE%02d.DAT;1', number))) end
    table.insert(exe.children, file(string.rep('Z', 29) .. ';1'))
    for _, child in ipairs(exe.children) do child.parent = exe end
    local root = dir('\0', dir('AAAAAAAA', dir('BBBBBBBB', dir('CCCCCCCC', file 'DDDDDDDD.EEE;1'))),
                     file('BIG.DAT;1', 5000), file('BOOT.EXE;1', 0, bootData), file('CHILD.EXE;1', 0, childExe(2048)),
                     dir(databaseName, file 'FILE.DAT;1', file 'LONGNAME.DAT;1', dir('STAGE', file 'A.B;1', file 'LONGNAME.DAT;1')),
                     exe, dir('N', dir('O', p)),
                     file('PSX.EXE;1', 0, bootData), file('SHORT.EXE;1', 0, childExe(0x12c)))
    if cnf then table.insert(root.children, file('SYSTEM.CNF;1', 0, cnf)) end
    -- Records 1 and 2 are "." and "..".
    while #root.children < 40 do
        table.insert(root.children, file(string.format('REC%02d.DAT;1', #root.children + 3)))
    end
    for _, child in ipairs(root.children) do child.parent = root end
    root.parent = root

    -- The path table goes level by level.
    local dirs = { root }
    local index = 1
    while index <= #dirs do
        local d = dirs[index]
        d.index = index
        if d == p then
            for number = #dirs + 1, 48 do
                local child = dir(string.format('DIR%02d', number), file 'F.DAT;1')
                child.parent = p
                table.insert(p.children, child)
            end
        end
        for _, child in ipairs(d.children) do if child.isDir then table.insert(dirs, child) end end
        index = index + 1
    end

    -- Sector 16 is the volume descriptor, 17 its terminator, 18 and 19 the path tables.
    local lba = 20
    for _, d in ipairs(dirs) do
        d.lba = lba
        d.size = 2048
        lba = lba + 1
    end
    for _, d in ipairs(dirs) do
        for _, f in ipairs(d.children) do
            if not f.isDir then
                f.lba = lba
                if f.data then
                    f.size = f.size > 0 and f.size or #f.data
                else
                    f.data = le32(lba) .. string.rep(string.char(lba % 256), f.size - 4)
                end
                lba = lba + math.ceil(#f.data / 2048)
            end
        end
    end
    local volumeSize = lba + 150

    local function record(node, name)
        local size = 33 + #name
        if size % 2 == 1 then size = size + 1 end
        return pad(string.char(size, 0) .. le32(node.lba) .. be32(node.lba) .. le32(node.size) .. be32(node.size) ..
                       '\126\1\1\0\0\0\0' .. string.char(node.isDir and 2 or 0, 0, 0) .. le16(1) .. be16(1) ..
                       string.char(#name) .. name, size)
    end

    local bin = Support.File.buffer()
    local iso = PCSX.isoBuilder(bin)
    local buffer = Support.NewLuaBuffer(2048)
    local written = 0
    local function sector(s)
        ffi.copy(buffer.data, pad(s, 2048), 2048)
        iso:writeSector(buffer:cast 'const uint8_t *', 2048, 'M2_FORM1')
        written = written + 1
    end
    for _ = 1, 16 do sector '' end

    local pathTables = { '', '' }
    for _, d in ipairs(dirs) do
        local tail = d.name .. (#d.name % 2 == 1 and '\0' or '')
        local head = string.char(#d.name, 0)
        pathTables[1] = pathTables[1] .. head .. le32(d.lba) .. le16(d.parent.index) .. tail
        pathTables[2] = pathTables[2] .. head .. be32(d.lba) .. be16(d.parent.index) .. tail
    end
    local pathSize = #pathTables[1]

    local function str(s, size) return pad(s, size, ' ') end
    local pvd = '\1' .. (identifier or 'CD001') .. '\1\0' .. str('PLAYSTATION', 32) .. str('CDCONF', 32) .. string.rep('\0', 8) .. le32(volumeSize) ..
                    be32(volumeSize) .. string.rep('\0', 32) .. le16(1) .. be16(1) .. le16(1) .. be16(1) .. le16(2048) ..
                    be16(2048) .. le32(pathSize) .. be32(pathSize) .. le32(18) .. le32(0) .. be32(19) .. be32(0) ..
                    record(root, '\0') .. string.rep(' ', 128 * 4 + 37 * 3)
    pvd = pvd .. string.rep(string.rep('0', 16) .. '\0', 4) .. '\1\0'
    pvd = pad(pvd, 1024) .. 'CD-XA001'
    sector(pvd)
    sector '\255CD001\1'
    sector(pathTables[1])
    sector(pathTables[2])
    for _, d in ipairs(dirs) do
        assert(written == d.lba)
        local s = record(d, '\0') .. record(d.parent, '\1')
        for _, child in ipairs(d.children) do s = s .. record(child, child.name) end
        assert(#s <= 2048)
        sector(s)
    end
    for _, d in ipairs(dirs) do
        for _, f in ipairs(d.children) do
            if not f.isDir then
                assert(written == f.lba)
                for at = 1, #f.data, 2048 do sector(f.data:sub(at, at + 2047)) end
            end
        end
    end
    for _ = 1, 150 do sector '' end
    -- Not iso:close(), which writes a volume descriptor of its own.
    bin:rSeek(0)
    return bin
end

return function(variant)
    local cnf = variants[variant]
    if cnf == nil then error('unknown variant ' .. tostring(variant)) end
    PCSX.CDRom.setIso(PCSX.openIso(build(cnf, 'DATABASE')))
    -- The test program swaps the disc for one where \DATABASE is called \DATA.
    PCSX.execSlots[0xd0] = function() PCSX.CDRom.openLid() end
    PCSX.execSlots[0xd1] = function() PCSX.CDRom.closeLid() end
    PCSX.execSlots[0xd2] = function() PCSX.CDRom.setIso(PCSX.openIso(build(cnf, 'DATA'))) end
    -- One without a file system, as an audio disc is, and the first one again.
    PCSX.execSlots[0xd3] = function() PCSX.CDRom.setIso(PCSX.openIso(build(cnf, 'DATABASE', 'NOISO'))) end
    PCSX.execSlots[0xd4] = function() PCSX.CDRom.setIso(PCSX.openIso(build(cnf, 'DATABASE'))) end
end
