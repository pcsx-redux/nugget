-- The lid and the disc, driven from the test through PCSX.execSlots.
local function buildIso()
    local out = Support.File.buffer()
    local builder = PCSX.isoBuilder(out)
    builder:writeLicense()
    builder:setSystemIdent('PLAYSTATION')
    builder:setVolumeIdent('CDSTATUS')
    local root = builder:createRoot(1)
    local content = Support.File.buffer()
    content:write('cdrom-status')
    content:rSeek(0)
    builder:createFile(root, 'TEST.TXT', content)
    builder:close()
    out:rSeek(0)
    return out
end
PCSX.execSlots[0xd0] = function() PCSX.CDRom.openLid() end
PCSX.execSlots[0xd1] = function() PCSX.CDRom.closeLid() end
PCSX.execSlots[0xd2] = function() PCSX.CDRom.setIso(PCSX.openIso(buildIso())) end
