# FT232H board presets for MONITOR_LINK=FT232H, one monitor build per board:
# the hardware has nowhere to store the link addresses. Select one with
# MONITOR_FT232H_BOARD, or pass MONITOR_FT232H_DATA / _STATUS / _EXP1_CONFIG
# directly. Addresses are KSEG1, see monitor/link-ft232h.h. Only orion,
# powerreplay and picodev-usb have run on silicon.
#
#   psx232h-a20   psx232h with A0 on A20, EXP1 widened to 8 MB
#   psx232h-a0    psx232h with A0 on A0, in the comms window at 0x1f060000
#   picodev-usb   Pico-Dev, FT232H emulation on its USB channel, EXP1 read
#                 delay 8 (lower delays corrupted transfers)
#   picodev-uart  Pico-Dev, same interface on its UART channel, same timing
#   piodev-lite   PIO-Dev-Lite, FT232H on the second 2 MB of /CS0 (derived
#                 from its netlist), EXP1 widened to 4 MB
#   orion         Orion's cart, an FTDI FIFO chip with A18 selecting status,
#                 both status bits active low (from psx232's support for it)
#   powerreplay   Power Replay with the PowerReplayUSB mod (A0 pad on A0):
#                 data 0x1f060008, status 0x1f060009 (writes only decode
#                 at 0x1f060008). EXP1 pre-strobe (bit 11) is needed: without
#                 it the write strobe comes before the data has settled, and
#                 some 0 bits arrive as 1 at any write delay. With it, reads
#                 fail at read delay 1 and work from 2; this uses 3

# FT232HBoards in psyqo/host-link.hh has the same values.

ifeq ($(MONITOR_FT232H_BOARD),psx232h-a20)
CPPFLAGS += -DMONITOR_FT232H_DATA=0xbf000000 -DMONITOR_FT232H_STATUS=0xbf100000
CPPFLAGS += '-DMONITOR_FT232H_EXP1_CONFIG=((23 << 16) | 0x2422)'
else ifeq ($(MONITOR_FT232H_BOARD),psx232h-a0)
CPPFLAGS += -DMONITOR_FT232H_DATA=0xbf060004 -DMONITOR_FT232H_STATUS=0xbf060005
else ifeq ($(MONITOR_FT232H_BOARD),picodev-usb)
CPPFLAGS += -DMONITOR_FT232H_DATA=0xbf000000 -DMONITOR_FT232H_STATUS=0xbf000001
CPPFLAGS += '-DMONITOR_FT232H_EXP1_CONFIG=((23 << 16) | 0x84)'
else ifeq ($(MONITOR_FT232H_BOARD),picodev-uart)
CPPFLAGS += -DMONITOR_FT232H_DATA=0xbf000002 -DMONITOR_FT232H_STATUS=0xbf000003
CPPFLAGS += '-DMONITOR_FT232H_EXP1_CONFIG=((23 << 16) | 0x84)'
else ifeq ($(MONITOR_FT232H_BOARD),piodev-lite)
CPPFLAGS += -DMONITOR_FT232H_DATA=0xbf200000 -DMONITOR_FT232H_STATUS=0xbf200001
CPPFLAGS += '-DMONITOR_FT232H_EXP1_CONFIG=((22 << 16) | 0x243f)'
else ifeq ($(MONITOR_FT232H_BOARD),orion)
CPPFLAGS += -DMONITOR_FT232H_DATA=0xbf020000 -DMONITOR_FT232H_STATUS=0xbf060000
CPPFLAGS += '-DMONITOR_FT232H_EXP1_CONFIG=((23 << 16) | 0x921)' -DMONITOR_FT232H_ACTIVE_LOW
else ifeq ($(MONITOR_FT232H_BOARD),powerreplay)
CPPFLAGS += -DMONITOR_FT232H_DATA=0xbf060008 -DMONITOR_FT232H_STATUS=0xbf060009
CPPFLAGS += '-DMONITOR_FT232H_EXP1_CONFIG=((19 << 16) | 0x2830)'
else ifneq ($(MONITOR_FT232H_BOARD),)
$(error unknown MONITOR_FT232H_BOARD '$(MONITOR_FT232H_BOARD)', see monitor/hosts/ft232h-boards.mk)
endif
