# pocketstation-memmap results

SCPH-5501, one PocketStation in slot 1, docked, kernel C110. All frames well
formed (/ACK on every exchange but the last, LEN1, LEN2 and trailer checked on
every read and write). Every address read three times with the same value.

- F_xxx (06000014h-060000FFh, 06000140h-060002FFh, 06000400h-06FFFFFFh) and
  BATT_xxx (0D800024h-0DFFFFFFh): zero at every offset read (up to the top of
  each range, power-of-two steps) while the block's real registers are
  non-zero. 5AA5C33Ch written to each range reads back zero, and no readable
  register of the block changes (from an earlier version of the write pass; the
  one behind POCKETSTATION_WRITES=true has not run on a console).
- LCD_xxx (0D000008h-0D0000FFh, 0D000180h-0D7FFFFFh): the last word read from
  LCD_VRAM, at every offset read. Bits 16-31 of LCD_MODE and LCD_CAL read the
  same way. Reads of BIOS ROM, F_xxx or BATT_xxx in between do not change it.
  5AA5C33Ch written to the range did not read back, and no readable register
  of the block changed (same earlier version).
- COM_xxx: during the transfer that reads it, 0C00001Ch-0C7FFFFFh reads
  00000002h at every offset, as does 0C00000Ch. COM_CTRL1 reads 3. COM_DATA is
  not read (it would pop the link's own RX byte), and the COM range is not
  written.
- INT_xxx: 0A00000Ch-0A7FFFFFh reads INT_MASK (BC0h).
- CLK_xxx: 0B000004h-0B7FFFFFh reads CLK_MODE (17h, bits 5-31 zero).
- IRDA_xxx: 0C800008h-0CFFFFFFh reads IRDA_MODE (2) at even words and
  IRDA_DATA (0) at odd words.
- IOP_STOP, IOP_START, 0D800018h and 0D80001Ch read zero, with IOP_CTRL 0Fh,
  IOP_DATA 12h and DAC_CTRL 0.
- 16bit reads at 0B80000Eh return bits 16-31 of RTC_TIME, as at 0B80000Ah, so
  the link cannot read bits 16-31 of RTC_DATE.
- F_WAIT1 and F_WAIT2 both read 4.
- Extra flash, 100h bytes: besides the serial number, 304h=0611h, 308h=0012h,
  30Ch=0010h, 37Eh=5400h, 380h=0052h, 388h=0007h, 3FEh=5500h, all other
  halfwords zero. LCD_CAL holds the value at 308h.
- Timer 2: a write to T2_RELOAD while the timer runs is ignored, also after the
  timer is stopped. A write while it is stopped changes RELOAD and COUNT. The
  case is in the POCKETSTATION_TIMER=true build only, the default build does
  not write.
