# sio1load

A 26-instruction serial loader for the PlayStation, small enough to enter as
cheat codes on a cheat cartridge. It receives one PS-EXE over the serial port
and jumps to it, which is enough to start a full loader or debug monitor on a
console that has nothing else installed.

`codes.txt` is the list to enter: 52 codes store the loader at 0x80000180, and
the last one points the exception vector at it. That one must stay last. They
assume a retail kernel, whose vector holds the handler address in the halfword
at 0x80000084. The next interrupt then starts the loader, which waits on SIO1
at 115200 8N1 without flow control. Send the program with:

    python3 sio1load.py program.ps-exe /dev/ttyUSB0

pyserial is needed for a real port. `host:port` works too, for the SIO1 server
of PCSX-Redux in raw mode.

What the program has to respect:

- Its entry point must be its load address. `sio1load.py` refuses it otherwise.
- It starts with interrupts off, inside an exception, on whatever stack the
  game was using. It has to set `$sp`, and `$gp` if it needs one.
- The vector still points at the loader. Write 0x0c80 back to the halfword at
  0x80000084 and flush the instruction cache before enabling interrupts.

The transfer has no checksum: if a byte is lost, the loader waits forever.

`make` rebuilds `codes.txt` from `loader.s`.
