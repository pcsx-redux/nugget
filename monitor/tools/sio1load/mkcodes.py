#!/usr/bin/env python3
# Turn loader.bin into 80xxxxxx cheat codes: the loader at 0x80000180, then
# one write that sends the exception vector there. The retail vector is
# lui k0, 0 / addiu k0, k0, 0x0c80 / jr k0; only the immediate changes, so the
# vector is never half patched. That code has to stay last.
import struct
import sys

BASE = 0x180
HOOK = 0x84

data = open(sys.argv[1], 'rb').read()
if len(data) % 4:
    sys.exit('loader is not a whole number of instructions')
for i, (half,) in enumerate(struct.iter_unpack('<H', data)):
    print('%08X %04X' % (0x80000000 + BASE + i * 2, half))
print('%08X %04X' % (0x80000000 + HOOK, BASE))
