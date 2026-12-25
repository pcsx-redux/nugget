-- card-write-error.c asks for these by number: from the next frame on, the card
-- in slot 1 or 2 says that its last write failed (FLAG bit 2), until a write
-- ends well. The flag is only reachable through a save state: a protobuf
-- message, where a field that comes again at the end replaces the first one.
local function failLastWrite(field)
    PCSX.nextTick(function()
        local state = PCSX.createSaveState()
        local size = #state
        local sio = { 7 * 8 + 2, 3, field * 8 % 128 + 128, math.floor(field / 16), 4 }
        state.size = size + #sio
        for i, byte in ipairs(sio) do state[size + i - 1] = byte end
        PCSX.loadSaveState(state)
    end)
end

-- The sound paces the emulator, and the test mostly waits for the card.
PCSX.settings.spu.Speed = 4

PCSX.execSlots[1] = function() failLastWrite(17) end
PCSX.execSlots[2] = function() failLastWrite(25) end

-- Take the card out of slot 1 or 2, or put it back.
PCSX.execSlots[3] = function()
    PCSX.settings.emulator.Mcd1Inserted = not PCSX.settings.emulator.Mcd1Inserted
end
PCSX.execSlots[4] = function()
    PCSX.settings.emulator.Mcd2Inserted = not PCSX.settings.emulator.Mcd2Inserted
end
