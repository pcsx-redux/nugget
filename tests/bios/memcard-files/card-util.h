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

#include "common/hardware/hwregs.h"
#include "common/hardware/irq.h"
#include "common/hardware/sio.h"
#include "common/psxlibc/direntry.h"
#include "common/syscalls/syscalls.h"

// The kernel's memory card calls that syscalls.h has no wrapper for, and the
// single sector reads and writes both card tests build on.
#define CARD_CALL(name, table, number, ret, ...) \
    NUGGET_BIOS_THUNK(cu_##name, table, number)  \
    NUGGET_BIOS_EXTERN ret __nugget_bios_cu_##name(__VA_ARGS__);

CARD_CALL(buInit, 0xa0, 0x55, int, void)
CARD_CALL(cardInfo, 0xa0, 0xab, int, int port)
CARD_CALL(cardLoad, 0xa0, 0xac, int, int port)
CARD_CALL(cardAuto, 0xa0, 0xad, int, int flag)
CARD_CALL(cardWriteTest, 0xa0, 0xaf, int, int port)
CARD_CALL(padInit2, 0xb0, 0x15, int, uint32_t type, uint32_t* buttons, int a, int b)
CARD_CALL(padDr, 0xb0, 0x16, uint32_t, void)
CARD_CALL(lseek, 0xb0, 0x33, int, int fd, int offset, int whence)
CARD_CALL(getc, 0xb0, 0x3a, int, int fd)
CARD_CALL(putc, 0xb0, 0x3b, int, int c, int fd)
CARD_CALL(format, 0xb0, 0x41, int, const char* device)
CARD_CALL(firstFile, 0xb0, 0x42, struct DirEntry*, const char* pattern, struct DirEntry* entry)
CARD_CALL(nextFile, 0xb0, 0x43, struct DirEntry*, struct DirEntry* entry)
CARD_CALL(rename, 0xb0, 0x44, int, const char* from, const char* to)
CARD_CALL(erase, 0xb0, 0x45, int, const char* name)
CARD_CALL(undelete, 0xb0, 0x46, int, const char* name)
CARD_CALL(delDrv, 0xb0, 0x48, int, const char* name)
CARD_CALL(initCard, 0xb0, 0x4a, int, int pads)
CARD_CALL(startCard, 0xb0, 0x4b, int, void)
CARD_CALL(stopCard, 0xb0, 0x4c, int, void)
CARD_CALL(cardInfoSub, 0xb0, 0x4d, int, int port)
CARD_CALL(getErrno, 0xb0, 0x54, int, void)
CARD_CALL(getError, 0xb0, 0x55, int, int fd)
CARD_CALL(getB0Table, 0xb0, 0x57, void**, void)
CARD_CALL(cardChan, 0xb0, 0x58, int, void)
CARD_CALL(clearPad, 0xb0, 0x5b, int, int flag)
CARD_CALL(cardStatus, 0xb0, 0x5c, int, int slot)
CARD_CALL(cardWait, 0xb0, 0x5d, int, int slot)
#define CU(name) __nugget_bios_cu_##name

#define LOG(...) ramsyscall_printf(__VA_ARGS__)

static void cardDelay(int count) {
    for (; count >= 0; count--) __asm__ __volatile__("");
}

// One byte to the selected card. Returns 1 if the card acknowledged it.
static int cardByte(uint8_t out, uint8_t* in) {
    cardDelay(60);
    SIOS[0].fifo = out;
    cardDelay(60);
    SIOS[0].ctrl |= SIO_CTRL_ERRRES;
    IREG = ~IRQ_CONTROLLER;
    int budget = 0x20000;
    while (!(IREG & IRQ_CONTROLLER) && --budget) __asm__ __volatile__("");
    IREG = ~IRQ_CONTROLLER;
    cardDelay(40);
    *in = SIOS[0].fifo;
    return budget != 0;
}

// What is in a slot (0 or 1), without the kernel's card driver, so call it
// before that one starts. Command 58h has a PocketStation answer 02 01 01 and
// writes nothing. One that is asleep may miss the first selects, so a slot
// counts as empty only after 20 of them over some seconds, and a card as an
// ordinary one only after three answers.
enum { SLOT_EMPTY, SLOT_CARD, SLOT_POCKETSTATION };
static int whatIsInSlot(int slot) {
    int answers = 0;
    int found = SLOT_EMPTY;
    int critical = enterCriticalSection();
    SIOS[0].ctrl = SIO_CTRL_IR;
    cardDelay(10);
    SIOS[0].baudRate = 0x0088;
    SIOS[0].mode = 13;
    for (int i = 0; i < 20 && answers < 3 && found != SLOT_POCKETSTATION; i++) {
        uint8_t in[5] = {0xff, 0xff, 0xff, 0xff, 0xff};
        SIOS[0].ctrl = SIO_CTRL_TXEN | SIO_CTRL_DTR | SIO_CTRL_ACKIRQEN | (slot ? SIO_CTRL_PORTSEL : 0);
        cardDelay(300);
        (void)SIOS[0].fifo;
        if (cardByte(0x81, &in[0])) {
            answers++;
            found = SLOT_CARD;
            int acked = cardByte(0x58, &in[1]);
            for (int j = 2; j < 5 && acked; j++) acked = cardByte(0, &in[j]);
            if (in[2] == 0x02 && in[3] == 0x01 && in[4] == 0x01) found = SLOT_POCKETSTATION;
        }
        SIOS[0].ctrl = 0;
        cardDelay(answers ? 2000 : 3000000);
    }
    if (critical) leaveCriticalSection();
    return found;
}

// The low level calls report on class F0000011h, the "bu" device on F4000001h.
enum { DONE, ERROR, TIMEOUT, NEWCARD, EVENTS };
static const uint32_t s_specs[EVENTS] = {0x0004, 0x8000, 0x0100, 0x2000};
static uint32_t s_hw[EVENTS];
static uint32_t s_bu[EVENTS];

static void openCardEvents() {
    for (int i = 0; i < EVENTS; i++) {
        s_hw[i] = syscall_openEvent(0xf0000011, s_specs[i], 0x2000, 0);
        s_bu[i] = syscall_openEvent(0xf4000001, s_specs[i], 0x2000, 0);
        syscall_enableEvent(s_hw[i]);
        syscall_enableEvent(s_bu[i]);
    }
}

static void closeCardEvents() {
    for (int i = 0; i < EVENTS; i++) {
        syscall_closeEvent(s_hw[i]);
        syscall_closeEvent(s_bu[i]);
    }
}

static void drain(uint32_t* events) {
    for (int i = 0; i < EVENTS; i++) syscall_testEvent(events[i]);
}

// Which of the events came, or -1 if none did.
static int waitFor(uint32_t* events) {
    for (uint32_t spin = 0; spin < 0x200000; spin++) {
        for (int i = 0; i < EVENTS; i++) {
            if (syscall_testEvent(events[i])) return i;
        }
    }
    return -1;
}

// A card says it is new on every access until something writes to it, which
// ends the access with NEWCARD. mcAllowNewCard lets the next one through.
static int sectorRead(int port, int sector, uint8_t* buffer) {
    for (int attempt = 0;; attempt++) {
        drain(s_hw);
        if (!syscall_mcReadSector(port, sector, buffer)) return -2;
        int e = waitFor(s_hw);
        if (e != NEWCARD || attempt) return e;
        syscall_mcAllowNewCard();
    }
}

static int sectorWrite(int port, int sector, const uint8_t* buffer) {
    for (int attempt = 0;; attempt++) {
        drain(s_hw);
        if (!syscall_mcWriteSector(port, sector, buffer)) return -2;
        int e = waitFor(s_hw);
        if (e != NEWCARD || attempt) return e;
        syscall_mcAllowNewCard();
    }
}
