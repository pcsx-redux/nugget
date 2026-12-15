# dma-f8fc results

SCPH-1001, SCPH-5501 and SCPH-7001 print the same 1F8010F8h sequence. Only
1F8010FCh differs between them.

The low 24 bits of 1F8010F8h never move while a transfer runs and change once,
at the end of it. The new value depends on the channel and on what ran before,
and not on MADR, BCR or the length. From 0BFAC688h after boot:

| transfer | low 24 bits after |
|---|---|
| DMA6 (OTC), first | E358D1 |
| DMA2 | E7581A |
| DMA6 after DMA2 | E3585A |
| DMA4 (SPU write) | E70AA3 |
| DMA6 after DMA4 | E31AA3 |
| DMA0 (MDEC in) | E72AE0 |
| DMA2 after DMA0 | EB3A21 |
| DMA6 after that | E33A62 |
| DMA2 after that | E73A22 |

The top byte reads 0Bh idle and 23h while DMA2 owns the bus, falling back to
0Bh in some chopping gaps and one read after CHCR busy clears. The first read
after starting DMA6 gives 0Ah, after DMA4 09h and after DMA0 03h.

1F8010FCh holds one value per console and no transfer changes it: 00000000h on
SCPH-5501, 00008004h on SCPH-1001, 00FFFFFFh on SCPH-7001. None read 00FFFFF7h.
