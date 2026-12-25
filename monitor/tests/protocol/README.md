# Protocol suite

`protocol.py` is a host that checks a running monitor against
[PROTOCOL.md](../../PROTOCOL.md): framing, every error reply the monitor
sends, memory and register access, SET_BAUD, STOP, and the hardware
breakpoints. It loads its own small programs, needs only Python 3, and covers
the byte links (SIO1, FT232H).

In PCSX-Redux:

    make -C openbios
    make -C monitor/hosts/retail all
    monitor/tests/protocol/run.sh <pcsx-redux> openbios/openbios.bin monitor/hosts/retail/monitor-retail.ps-exe

Leave the PS-EXE out to test the monitor built into an OpenBIOS image
(`make -C openbios MONITOR=1 MONITOR_LINK=SIO1`). `CPU=-dynarec` runs on the
dynarec, which has neither the cop0 debug unit nor address errors on loads, so
the breakpoint tests and the fault test are left out.

On a console, start the monitor as usual, then:

    monitor/tests/protocol/protocol.py --loader monitor-retail.ps-exe /dev/ttyUSB0

FT232H links need `--reload 0`, as they have no line rate to set. `--loader`
is for the retail host: it starts that monitor again, from the monitor. Test names after the port run those alone.

The suite has run on a console (SCPH-1001, SIO1). What only a console shows:

- The reason of a watch stop. PCSX-Redux does not set the status bits of
  DCIC, so the monitor reports BREAKPOINT there; `--emulator`, which `run.sh`
  passes, expects that.
- That an exec breakpoint stops before its instruction. PCSX-Redux runs the
  instruction first, with the PC already back on it.
- Receive overruns. The emulator's receive buffer has no end and does not
  follow RTS.
