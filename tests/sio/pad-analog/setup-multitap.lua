-- A multitap on port 1 with an analog pad in slot A.
dofile('tests/sio/rumble/setup.lua')
PCSX.settings.pads[1].Multitap = true
