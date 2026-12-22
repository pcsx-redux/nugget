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

#include "common/syscalls/syscalls.h"

// The kernel's memory card calls that syscalls.h has no wrapper for, and the
// single sector reads and writes both card tests build on.
#define CARD_CALL(name, table, number, ret, ...) \
    NUGGET_BIOS_THUNK(cu_##name, table, number)  \
    NUGGET_BIOS_EXTERN ret __nugget_bios_cu_##name(__VA_ARGS__);

CARD_CALL(cardLoad, 0xa0, 0xac, int, int port)
CARD_CALL(cardAuto, 0xa0, 0xad, int, int flag)
CARD_CALL(lseek, 0xb0, 0x33, int, int fd, int offset, int whence)
CARD_CALL(format, 0xb0, 0x41, int, const char* device)
CARD_CALL(erase, 0xb0, 0x45, int, const char* name)
CARD_CALL(initCard, 0xb0, 0x4a, int, int pads)
CARD_CALL(startCard, 0xb0, 0x4b, int, void)
CARD_CALL(stopCard, 0xb0, 0x4c, int, void)
CARD_CALL(cardStatus, 0xb0, 0x5c, int, int slot)
#define CU(name) __nugget_bios_cu_##name

#define LOG(...) ramsyscall_printf(__VA_ARGS__)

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
