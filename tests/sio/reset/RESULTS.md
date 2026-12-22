# sio-reset results

SCPH-1001, measured with a longer probe built on the same register writes,
which also filled the RX FIFO and had a byte in flight. Both ports behave the
same. Writing CR with bit 6 set leaves CR, MR and BR all reading 0, bit 6
included, and they stay 0 when CR is written again. SR drops to TX ready and
TX finished (005h) plus the live DSR/CTS inputs, with the parity, overrun,
framing and IRQ flags cleared. The RX FIFO is emptied (RX ready clears, only
bytes received afterwards count) and a byte being sent is aborted. The baud
timer reads 0 on SIO0 and keeps counting down on SIO1.

This test on an SCPH-5501:

```
SIORST port 0
SIORST before stat=205 mode=003d ctrl=1c01 baud=0088
SIORST after  stat=005 mode=0000 ctrl=0000 baud=0000
SIORST rewrite stat=205 mode=0000 ctrl=1c01 baud=0000
SIORST port 1
SIORST before stat=38d mode=007e ctrl=0c27 baud=0012
SIORST after  stat=185 mode=0000 ctrl=0000 baud=0000
SIORST rewrite stat=385 mode=0000 ctrl=0c27 baud=0000
SIORST-PASS
```
