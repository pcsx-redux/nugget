#!/usr/bin/env python3
# Send a PS-EXE to the loader:
#   sio1load.py file.ps-exe /dev/ttyUSB0
# The port can also be host:port, for Redux's SIO1 server in raw mode.
import socket
import struct
import sys

if len(sys.argv) != 3:
    sys.exit('usage: sio1load.py file.ps-exe <serial port | host:port>')
exe, port = sys.argv[1:]
data = open(exe, 'rb').read()
if data[:8] != b'PS-X EXE':
    sys.exit(exe + ': not a PS-EXE')
pc, gp, addr, size = struct.unpack_from('<IIII', data, 0x10)
if addr != pc:
    sys.exit('%s: entry point 0x%08x is not the load address 0x%08x' % (exe, pc, addr))
text = data[2048:2048 + size]
if size == 0 or len(text) != size:
    sys.exit(exe + ': empty or truncated')

# Everything goes out last byte first.
blob = struct.pack('<II', addr + size, addr)[::-1] + text[::-1]

if ':' in port and not port.startswith('/'):
    host, tcp = port.rsplit(':', 1)
    with socket.create_connection((host, int(tcp))) as s:
        s.sendall(blob)
else:
    import serial
    with serial.Serial(port, 115200) as s:
        s.write(blob)
        s.flush()
print('sent %d bytes, 0x%08x-0x%08x' % (size, addr, addr + size))
