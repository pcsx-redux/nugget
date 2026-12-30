-- For pad-empty-port.c: no controllers, and a log of what the driver does to
-- SIO0. While the program has it on (slot 1 starts it, slot 2 stops it), every
-- read of the data register and every write to the control register goes to the
-- scratchpad: a count, then for each the cycle and the value, FFFFFFFFh for a read.
local ffi = require('ffi')

for port = 1, 2 do
    PCSX.settings.pads[port].Connected = false
    PCSX.SIO0.slots[port].pads[1].map()
end

local log = ffi.cast('uint32_t*', PCSX.getScratchPtr())
local ram = ffi.cast('uint32_t*', PCSX.getMemPtr())
local on = false

local function add(value)
    local count = log[0]
    if not on or count >= 100 then return true end
    log[1 + count * 2] = tonumber(PCSX.getCPUCycles() % 0x100000000ULL)
    log[2 + count * 2] = value
    log[0] = count + 1
    return true
end

-- Kept in a global, or they would be collected.
padEmptyPortBreakpoints = {
    PCSX.addBreakpoint(0x1f801040, 'Read', 1, 'SIO0 data', function() return add(0xffffffff) end),
    PCSX.addBreakpoint(0x1f80104a, 'Write', 2, 'SIO0 control', function()
        -- The value is still in the register that the store names.
        local regs = PCSX.getRegisters()
        local code = ram[bit.rshift(bit.band(regs.pc, 0x1fffff), 2)]
        return add(bit.band(regs.GPR.r[bit.band(bit.rshift(code, 16), 31)], 0xffff))
    end),
}

PCSX.execSlots[1] = function() log[0] = 0 on = true end
PCSX.execSlots[2] = function() on = false end
