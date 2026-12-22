-- memcard-eject.cpp asks for these by number: pull the card out of slot 1, and
-- put it back.
PCSX.settings.emulator.Mcd1Inserted = true
PCSX.execSlots[1] = function() PCSX.settings.emulator.Mcd1Inserted = false end
PCSX.execSlots[2] = function() PCSX.settings.emulator.Mcd1Inserted = true end
