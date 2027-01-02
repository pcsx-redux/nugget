/*

MIT License

Copyright (c) 2026 PCSX-Redux authors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

*/

#pragma once

#include <stdint.h>

/* Resident debug monitor. Opcodes, error codes, and event reasons follow
   the monitor protocol design (sections 3, 6, 9). The high nibble of a TYPE
   encodes direction: 0x0_/0x2_ host-originated, 0x4_ PS1 response, 0x8_ PS1
   async event. */

/* Host -> PS1 commands */
#define MON_PING 0x01
#define MON_READ_MEM 0x02
#define MON_WRITE_MEM 0x03
#define MON_GET_REGS 0x04
#define MON_SET_REG 0x05
#define MON_SET_BP 0x06
#define MON_CLR_BP 0x07
#define MON_LOAD 0x08
#define MON_RUN 0x09
#define MON_CONT 0x0A
#define MON_STOP 0x0B
#define MON_STEP 0x0C       /* reserved / deferred */
#define MON_SET_BAUD 0x0D   /* SIO1 line rate, design section 2a */
#define MON_READ_VRAM 0x0E  /* with MON_CAP_VRAM only */
#define MON_GET_DISPLAY 0x0F /* with MON_CAP_VRAM only */

/* Bit 15 on WRITE_MEM or LOAD: the payload is an LZ4 stream (monitor/lz4stream.h). */
#define MON_LZ4 0x8000

/* Capability bits, in HELLO and PONG. */
#define MON_CAP_LZ4 0x0001
/* STOP while RUNNING is read: the target stops with STOPPED INTERRUPT at its
   next interrupt after the frame arrives (byte links only). */
#define MON_CAP_STOP 0x0002
/* The monitor is entered from the kernel exception handler's fourth patch
   slot, ahead of the handler chains, so a program that resets the chains
   does not lose it. Without it the monitor rides the priority-0 chain only. */
#define MON_CAP_SLOT 0x0004
/* The link holds a whole bulk frame while the monitor is busy with the one
   before (FT232H: USB flow control behind the chip's FIFO), so the host may
   send the next WRITE_MEM/LOAD frame before the previous one's ACK. Not on
   SIO1, whose 8-byte FIFO overruns. */
#define MON_CAP_PIPELINE 0x0008
/* The board has a watchdog the monitor kicks, and RUN's features word
   decides whether it keeps kicking while the target runs. */
#define MON_CAP_WATCHDOG 0x0010
/* READ_VRAM and GET_DISPLAY. The resident monitor does not have them: a
   program with psyqo's monitor can (PROTOCOL.md, section 14). */
#define MON_CAP_VRAM 0x0020

/* RUN's optional features word. A RUN without it gets MON_FEAT_DEFAULT. */
#define MON_FEAT_WATCHDOG 0x0001
#define MON_FEAT_DEFAULT MON_FEAT_WATCHDOG

/* LZ4 WRITE_MEM/LOAD on SIO1 by default: the wire is slow enough that decoding
   hides under it. Elsewhere decoding would cost more than it saves. */
#if defined(MONITOR_LINK_SIO1) && !defined(MONITOR_NO_LZ4) && !defined(MONITOR_LZ4)
#define MONITOR_LZ4 1
#endif

/* PS1 -> host responses / events */
#define MON_ACK 0x40
#define MON_DATA 0x41
#define MON_REGS 0x42
#define MON_PONG 0x43
#define MON_ERROR 0x4F
#define MON_HELLO 0x80
#define MON_STOPPED 0x81

/* ERROR payload codes (section 9) */
#define MON_EBADCMD 0x01
#define MON_EBADSTATE 0x02
#define MON_EBADADDR 0x03
#define MON_EBADREG 0x04
#define MON_EBADLEN 0x05
#define MON_ECKSUM 0x06
#define MON_ENOFD 0x07
#define MON_EDECODE 0x08

/* STOPPED reason codes (section 6) */
#define MON_STOP_BREAKPOINT 0x01
#define MON_STOP_INTERRUPT 0x02
#define MON_STOP_DATA_WATCH 0x03
#define MON_STOP_FAULT 0x04

#define MON_PROTO_VER 0x0002

/* Monitor entry. Never returns: it takes over from boot()'s terminal path,
   brings up the transport, announces HELLO, and runs the command loop. */
void monitorMain(void) __attribute__((noreturn));
