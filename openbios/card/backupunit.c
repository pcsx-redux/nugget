/*

MIT License

Copyright (c) 2021 PCSX-Redux authors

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

#include "openbios/card/backupunit.h"

#include <stdint.h>

#include "common/kernel/events.h"
#include "common/psxlibc/setjmp.h"
#include "common/psxlibc/string.h"
#include "common/syscalls/syscalls.h"
#include "openbios/card/card.h"
#include "openbios/fileio/fileio.h"
#include "openbios/kernel/events.h"
#include "openbios/kernel/libcmisc.h"
#include "openbios/kernel/setjmp.h"
#include "openbios/sio0/card.h"

int g_buOperation[2];
int g_buAutoFormat;

struct BuDirectoryEntry g_buDirEntries[2][15];
uint8_t g_buBuffer[2][128];
int32_t g_buBroken[2][20];

static int s_buCurrentState[2];
static int s_buCurrentSector[2];
static int s_buReplacement[2];
static int s_buRetired[2];
// The sector to replace is this many before the current one, 1 or 0.
static int s_buBehind[2];
static int s_buCurrentFailed[2];

static void buClear() {
    g_buOperation[1] = 0;
    g_buOperation[0] = 0;
    g_buAutoFormat = 0;

    mcResetStatus(0);
    mcResetStatus(1);

    struct BuDirectoryEntry *ptr1 = g_buDirEntries[0], *ptr2 = g_buDirEntries[1];

    for (unsigned i = 0; i < 15; i++) {
        psxbzero(ptr1, sizeof(struct BuDirectoryEntry));
        psxbzero(ptr2, sizeof(struct BuDirectoryEntry));

        ptr1->allocState = ptr2->allocState = 0xa0;
        ptr1->nextBlock = ptr2->nextBlock = -1;
        ptr1->fileSize = ptr2->fileSize = 0;
        ptr1++;
        ptr2++;
    }
}

static void buComputeSectorChecksum(uint8_t *buffer) {
    uint8_t checksum = 0;
    for (unsigned i = 0; i < 0x7f; i++) checksum ^= buffer[i];
    buffer[0x7f] = checksum;
}

static int buVerifySectorChecksum(uint8_t *buffer) {
    uint8_t checksum = 0;
    for (unsigned i = 0; i < 0x7f; i++) checksum ^= buffer[i];
    return buffer[0x7f] == checksum;
}

// Sectors 16 to 35 each name a broken sector, and sectors 36 to 55 hold the data
// of those. Returns the first entry that is free, or -1.
static int buFindReplacement(int port) {
    for (int index = 0; index < 20; index++) {
        if (g_buBroken[port][index] == -1) return index;
    }
    return -1;
}

// g_buBroken only gets the sector when the card has this.
static uint8_t *buMakeBrokenEntry(int port, int32_t sector) {
    uint8_t *buffer = g_buBuffer[port];
    psxbzero(buffer, 0x80);
    memcpy(buffer, &sector, 4);
    buComputeSectorChecksum(buffer);
    return buffer;
}

// A card reports a failed write with the next command, so this asks it after the
// write. What the write itself reports, 4, is about the one before.
static int buWriteAndCheck(int deviceId, int sector, uint8_t *buffer) {
    int port = deviceId >= 0 ? deviceId : deviceId + 15;
    port >>= 4;
    if (!syscall_mcWriteSector(deviceId, sector, buffer)) return 0;
    int status = mcWaitForStatusAndReturnIndex(port);
    if ((status != 0) && (status != 4)) return 0;
    return cardInfo(deviceId) && mcWaitForStatus(port);
}

// When the sector had a replacement already, that one is what failed. Its entry
// names the replacement itself then, or a read would find it before the new one.
// The retail kernel leaves it, and names the replacement in the new entry. There
// is more than one such entry when a call before failed in between.
int buReallocateBrokenSectorAndRetry(int deviceId, int sector, char *buffer) {
    int port = deviceId >= 0 ? deviceId : deviceId + 15;
    port >>= 4;

    int index;
    while ((index = buFindReplacement(port)) != -1) {
        if (buWriteAndCheck(deviceId, index + 36, (uint8_t *)buffer) &&
            buWriteAndCheck(deviceId, index + 16, buMakeBrokenEntry(port, sector))) {
            g_buBroken[port][index] = sector;
            int retired;
            while ((retired = buGetReallocated(port, sector)) != (index + 36)) {
                if (!buWriteAndCheck(deviceId, retired - 20, buMakeBrokenEntry(port, retired))) return 0;
                g_buBroken[port][retired - 36] = retired;
            }
            return 1;
        }
        g_buBroken[port][index] = -2;  // no good either
    }

    return 0;
}

int buFormat(int deviceId) {
    int port = deviceId < 0 ? deviceId + 15 : deviceId;
    port >>= 4;

    uint8_t *const buffer = g_buBuffer[port];

    psxbzero(buffer, 0x80);
    buffer[0] = 'M';
    buffer[1] = 'C';
    buComputeSectorChecksum(buffer);
    syscall_mcAllowNewCard();

    if (!syscall_mcWriteSector(deviceId, 0, buffer)) return 0;
    mcWaitForStatus(port);

    for (unsigned i = 0; i < 15; i++) {
        struct BuDirectoryEntry *entry = &g_buDirEntries[port][i];
        psxbzero(entry, sizeof(struct BuDirectoryEntry));
        entry->allocState = 0xa0;
        entry->fileSize = 0;
        entry->nextBlock = -1;
        memcpy(buffer, entry, sizeof(struct BuDirectoryEntry));
        buComputeSectorChecksum(buffer);
        if (!syscall_mcWriteSector(deviceId, i + 1, buffer)) return 0;
        mcWaitForStatusAndReturnIndex(port);
    }

    for (unsigned i = 0; i < 20; i++) {
        int32_t *broken = &g_buBroken[port][i];
        *broken = -1;
        memcpy(buffer, broken, sizeof(uint32_t));
        buComputeSectorChecksum(buffer);
        if (!syscall_mcWriteSector(deviceId, i + 16, buffer)) return 0;
        mcWaitForStatusAndReturnIndex(port);
    }

    return 1;
}

static int buValidateEntryAndCorrect(int port, int entryId) {
    struct BuDirectoryEntry *entries = g_buDirEntries[port];
    struct BuDirectoryEntry *entry = &entries[entryId];

    uint8_t mask;

    switch (entry->allocState) {
        case 0x51:
            mask = 0xa0;
            break;
        case 0xa1:
            mask = 0x50;
            break;
        default:
            return 0;
    }

    int32_t size = entry->fileSize;
    int16_t next = entry->nextBlock;

    if (size < 0) size += 0x1fff;
    int blocks = size >> 13;
    blocks--;

    if ((blocks > 0) && (next != -1)) {
        int16_t ptr = next;
        int count = blocks;
        while (mask != ((entries[ptr].allocState) & 0xf0)) {
            ptr = entries[ptr].nextBlock;
            if ((--count < 0) || (ptr == -1)) return 0;
        }

        entry->name[0] = 0;
        entry->allocState = 0xa0;
        entry->fileSize = 0;
        entry->nextBlock = -1;

        while ((blocks > 0) && (next != -1)) {
            entry = &entries[next];
            next = entry->nextBlock;
            blocks--;
            entry->allocState = 0xa0;
            entry->fileSize = 0;
            entry->nextBlock = -1;
        }

        return 1;
    }

    return 0;
}

int buInit(int deviceId) {
    syscall_mcAllowNewCard();

    int port = deviceId < 0 ? deviceId + 15 : deviceId;
    port >>= 4;

    uint8_t *const buffer = g_buBuffer[port];
    struct BuDirectoryEntry *const dirEntries = g_buDirEntries[port];
    int32_t *const broken = g_buBroken[port];

    if (!syscall_mcReadSector(deviceId, 0, buffer)) goto buInitFailure;
    if (!mcWaitForStatus(port)) goto buInitFailure;
    if (buffer[0] != 'M' || buffer[1] != 'C') {
        if (g_buAutoFormat) return buFormat(deviceId);
        goto buInitFailure;
    }
    syscall_mcAllowNewCard();
    syscall_mcWriteSector(deviceId, 0x3f, buffer);
    mcWaitForStatus(port);
    for (unsigned i = 0; i < 15; i++) {
        psxbzero(&dirEntries[i], sizeof(struct BuDirectoryEntry));
        dirEntries[i].allocState = 0xa0;
        dirEntries[i].fileSize = 0;
    }
    for (unsigned i = 0; i < 15; i++) {
        if (!syscall_mcReadSector(deviceId, i + 1, buffer)) goto buInitFailure;
        if (!mcWaitForStatus(port)) goto buInitFailure;
        if (!buVerifySectorChecksum(buffer)) goto buInitFailure;
        memcpy(&dirEntries[i], buffer, sizeof(struct BuDirectoryEntry));
    }
    uint32_t entriesStates[15];
    for (unsigned i = 0; i < 15; i++) {
        entriesStates[i] = 0;
        // this makes no sense, as it'll get overwritten by the next loop
        if (buValidateEntryAndCorrect(port, i)) entriesStates[i] = 0x52;
    }
    for (unsigned i = 0; i < 15; i++) entriesStates[i] = 0;
    for (unsigned i = 0; i < 15; i++) {
        uint32_t allocState = dirEntries[i].allocState;
        if ((allocState != 0x51) && (allocState != 0xa1)) continue;
        entriesStates[i] = 1;
        int32_t size = dirEntries[i].fileSize;
        int16_t next = dirEntries[i].nextBlock;
        if (size < 0) size += 0x1fff;
        int blocks = size >> 13;
        while ((--blocks > 0) && (next != -1)) {
            entriesStates[next]++;
            next = dirEntries[next].nextBlock;
        }
    }
    for (unsigned i = 0; i < 15; i++) {
        if (entriesStates[i] != 0) continue;
        dirEntries[i].fileSize = 0;
        dirEntries[i].allocState = 0xa0;
        dirEntries[i].nextBlock = -1;
    }
    for (unsigned i = 0; i < 20; i++) {
        if (!syscall_mcReadSector(deviceId, i + 16, buffer)) goto buInitFailure;
        if (!mcWaitForStatus(port)) goto buInitFailure;
        if (!buVerifySectorChecksum(buffer)) goto buInitFailure;
        memcpy(&broken[i], buffer, 4);
    }

    return 1;

buInitFailure:
    for (unsigned i = 0; i < 15; i++) {
        psxbzero(&dirEntries[i], sizeof(struct BuDirectoryEntry));
    }
    for (unsigned i = 0; i < 20; i++) {
        broken[i] = -1;
    }

    return 0;
}

int initBackupUnit() {
    g_buOperation[1] = 0;
    g_buOperation[0] = 0;

    buClear();
    buInit(0x00);
    buInit(0x10);
    return 0;
}

int cardInfo(int deviceId) {
    int port = deviceId >= 0 ? deviceId : deviceId + 15;
    port >>= 4;
    g_buOperation[port] = 1;
    int ret = syscall_cardInfoInternal(deviceId);
    if (!ret) g_buOperation[port] = 0;
    return ret != 0;
}

void buFinishAndTrigger(int port, int spec) {
    // When the program has seen the other slot's error, this event is not that
    // one, and a call that waits for this slot takes it back.
    if ((g_mcUnseenError[1 - port] == spec) && !isEventPending(EVENT_BU, spec)) g_mcUnseenError[1 - port] = 0;
    switch (g_buOperation[port]) {
        case 2:
        case 3:
        case 5:
        case 7:
            if (spec != 0x0004) g_mcUnseenError[port] = spec;
    }
    g_buOperation[port] = 0;
    s_buCurrentState[port] = 0;
    s_buCurrentSector[port] = 0;
    syscall_deliverEvent(EVENT_BU, spec);
}

static int buWriteSpare(int deviceId, int port) {
    int index = buFindReplacement(port);
    if (index == -1) return 0;
    s_buReplacement[port] = index;
    s_buCurrentState[port] = 1;
    return syscall_mcWriteSector(deviceId, index + 36, (uint8_t *)g_buOpBuffer[port] - s_buBehind[port] * 0x80);
}

// The next entry to retire, or the current sector when there is none left.
static int buRetireNext(int deviceId, int port, int sector) {
    int retired = s_buRetired[port] = buGetReallocated(port, sector);
    if (retired != (s_buReplacement[port] + 36)) {
        s_buCurrentState[port] = 5;
        return syscall_mcWriteSector(deviceId, retired - 20, buMakeBrokenEntry(port, retired));
    }
    if (!s_buCurrentFailed[port]) return 2;
    s_buCurrentFailed[port] = 0;
    s_buBehind[port] = 0;
    // Nothing replaces what went past the end of the file.
    if (buRelativeToAbsoluteSector(port, g_buOpFile[port]->LBA, g_buOpSectorStart[port]) == -1) return 2;
    return buWriteSpare(deviceId, port);
}

// What buReallocateBrokenSectorAndRetry does, for operation 5: each time a
// command of it has ended, this starts the next one. Even states are the end of
// a question to the card, and odd ones that of a write, which one follows.
// Returns 0 when the transfer has failed, and 2 when it can go on.
static int buReplacementStep(int deviceId, int port, int isFine) {
    int index = s_buReplacement[port];
    int32_t *broken = g_buBroken[port];
    int sector = buRelativeToAbsoluteSector(port, g_buOpFile[port]->LBA, g_buOpSectorStart[port] - s_buBehind[port]);
    int state = s_buCurrentState[port]++;
    if ((state & 1) && isFine) return syscall_cardInfoInternal(deviceId);
    switch (state) {
        case 0:  // the current sector
            s_buCurrentFailed[port] = !isFine;
            return buWriteSpare(deviceId, port);
        case 2:  // the spare sector
            if (!isFine) break;
            return syscall_mcWriteSector(deviceId, index + 16, buMakeBrokenEntry(port, sector));
        case 4:  // its entry
            if (!isFine) break;
            broken[index] = sector;
            return buRetireNext(deviceId, port, sector);
        case 5:
        case 6:  // the entry of a replacement that failed
            if (!isFine) return 0;
            broken[s_buRetired[port] - 36] = s_buRetired[port];
            return buRetireNext(deviceId, port, sector);
    }
    broken[index] = -2;  // no good either
    return buWriteSpare(deviceId, port);
}

void buLowLevelOpCompleted() {
    int deviceId = syscall_mcGetLastDevice();
    int port = deviceId >= 0 ? deviceId : deviceId + 15;
    port >>= 4;
    g_mcStatus[port] = MC_STATUS_SUCCESS;
    uint8_t *buffer = g_buBuffer[port];
    struct BuDirectoryEntry *dirEntries = g_buDirEntries[port];
    int32_t *broken = g_buBroken[port];
    struct File *file = g_buOpFile[port];

    switch (g_buOperation[port]) {
        case 0:
            break;
        case 7:
            syscall_deliverEvent(file->fd, 0x0004);
            file->offset += 0x80;
            // fallthrough
        case 1:
        case 8:
            buFinishAndTrigger(port, 0x0004);
            break;
        case 2: {
            if (--g_buOpSectorCount[port] == 0) {
                buFinishAndTrigger(port, 0x0004);
                syscall_deliverEvent(g_buOpFile[port]->fd, 0x0004);
                break;
            }
            g_buOpBuffer[port] += 0x80;
            file->offset += 0x80;
            int absoluteSector = buRelativeToAbsoluteSector(port, file->LBA, ++g_buOpSectorStart[port]);
            int actualSector = buGetReallocated(port, absoluteSector);
            if (actualSector == -1) actualSector = absoluteSector;
            if (!syscall_mcReadSector(deviceId, actualSector, g_buOpBuffer[port])) {
                g_mcStatus[port] = MC_STATUS_ERROR1;
                buFinishAndTrigger(port, 0x8000);
            }
            break;
        }
        case 5: {
            int result = buReplacementStep(deviceId, port, 1);
            if (!result) {
                g_mcStatus[port] = MC_STATUS_ERROR1;
                buFinishAndTrigger(port, 0x8000);
            }
            if (result != 2) break;
            s_buCurrentState[port] = 0;
            g_buOperation[port] = 3;
            // fallthrough
        }
        case 3: {
            if (--g_buOpSectorCount[port] == 0) {
                g_mcStatus[port] = MC_STATUS_PENDING;
                if (!cardInfo(deviceId)) {
                    g_mcStatus[port] = MC_STATUS_ERROR1;
                    buFinishAndTrigger(port, 0x8000);
                }
                g_buOperation[port] = 7;
                break;
            }
            g_buOpBuffer[port] += 0x80;
            file->offset += 0x80;
            int absoluteSector = buRelativeToAbsoluteSector(port, file->LBA, ++g_buOpSectorStart[port]);
            int actualSector = buGetReallocated(port, absoluteSector);
            if (actualSector == -1) actualSector = absoluteSector;
            g_buOpActualSector[port] = actualSector;
            if (!syscall_mcWriteSector(deviceId, actualSector, g_buOpBuffer[port])) {
                g_mcStatus[port] = MC_STATUS_ERROR1;
                buFinishAndTrigger(port, 0x8000);
            }
            break;
        }
        case 4:
            switch (s_buCurrentState[port]) {
                case 1:
                    if ((buffer[0] != 'M') || (buffer[1] != 'C')) {
                        g_mcStatus[port] = MC_STATUS_ERROR3;
                        buFinishAndTrigger(port, 0x2000);
                        return;
                    }
                    for (unsigned int i = 0; i < 15; i++) {
                        psxbzero(&dirEntries[i], sizeof(struct BuDirectoryEntry));
                        dirEntries[i].fileSize = 0;
                        dirEntries[i].nextBlock = -1;
                        dirEntries[i].allocState = 0xa0;
                    }
                    if (!syscall_mcReadSector(deviceId, 1, buffer)) {
                        g_mcStatus[port] = MC_STATUS_ERROR1;
                        buFinishAndTrigger(port, 0x8000);
                        return;
                    }
                    s_buCurrentSector[port] = 0;
                    s_buCurrentState[port] = 2;
                    break;
                case 2:
                    if (buVerifySectorChecksum(buffer)) {
                        memcpy(&dirEntries[s_buCurrentSector[port]], buffer, sizeof(struct BuDirectoryEntry));
                    }
                    if (++s_buCurrentSector[port] < 15) {
                        if (syscall_mcReadSector(deviceId, s_buCurrentSector[port] + 1, buffer)) return;
                        g_mcStatus[port] = MC_STATUS_ERROR1;
                        buFinishAndTrigger(port, 0x8000);
                        return;
                    }
                    uint32_t entriesStates[15];
                    for (unsigned i = 0; i < 15; i++) {
                        entriesStates[i] = 0;
                        if (buValidateEntryAndCorrect(port, i)) entriesStates[i] = 0x52;  // this makes no sense
                    }
                    for (unsigned i = 0; i < 15; i++) entriesStates[i] = 0;
                    for (unsigned i = 0; i < 15; i++) {
                        uint32_t allocState = dirEntries[i].allocState;
                        if (allocState != 0x51) continue;
                        entriesStates[i] = 1;
                        int32_t size = dirEntries[i].fileSize;
                        int16_t next = dirEntries[i].nextBlock;
                        if (size < 0) size += 0x1fff;
                        int blocks = size >> 13;
                        while ((--blocks > 0) && (next != -1)) {
                            entriesStates[next]++;
                            next = dirEntries[next].nextBlock;
                        }
                    }
                    for (unsigned i = 0; i < 15; i++) {
                        if (entriesStates[i] != 0) continue;
                        // what ?
                        dirEntries[i].fileSize = 0;
                        dirEntries[i].allocState = 0xa0;
                        dirEntries[i].nextBlock = -1;
                    }
                    for (unsigned i = 0; i < 20; i++) {
                        broken[i] = -1;
                    }
                    if (!syscall_mcReadSector(deviceId, 16, buffer)) {
                        buFinishAndTrigger(port, 0x8000);
                    }
                    s_buCurrentSector[port] = 0;
                    s_buCurrentState[port] = 3;
                    break;
                case 3:
                    if (buVerifySectorChecksum(buffer)) {
                        memcpy(&broken[s_buCurrentSector[port]], buffer, 4);
                    }
                    if (++s_buCurrentSector[port] < 20) {
                        if (syscall_mcReadSector(deviceId, s_buCurrentSector[port] + 16, buffer)) return;
                        g_mcStatus[port] = MC_STATUS_ERROR1;
                        buFinishAndTrigger(port, 0x8000);
                        return;
                    }
                    buFinishAndTrigger(port, 0x0004);
                    break;
            }
            break;
        default:
            g_mcStatus[port] = MC_STATUS_ERROR1;
            buFinishAndTrigger(port, 0x8000);
            break;
    }
}

void buLowLevelOpError1() {
    int deviceId = syscall_mcGetLastDevice();
    int port = deviceId >= 0 ? deviceId : deviceId + 15;
    port >>= 4;

    if ((g_buOperation[port] == 5) && buReplacementStep(deviceId, port, 0)) return;
    g_mcStatus[port] = MC_STATUS_ERROR1;
    if (g_buOperation[port]) buFinishAndTrigger(port, 0x8000);
}

void buLowLevelOpError2() {
    int deviceId = syscall_mcGetLastDevice();
    int port = deviceId >= 0 ? deviceId : deviceId + 15;
    port >>= 4;
    g_mcStatus[port] = MC_STATUS_ERROR2;

    if (g_buOperation[port]) buFinishAndTrigger(port, 0x0100);
}

void buLowLevelOpError3() {
    int deviceId = syscall_mcGetLastDevice();
    int port = deviceId >= 0 ? deviceId : deviceId + 15;
    port >>= 4;
    g_mcStatus[port] = MC_STATUS_ERROR3;

    if (g_buOperation[port]) buFinishAndTrigger(port, 0x2000);
}

// The write that just ended is fine, but the card says that the one before it
// was not.
void buLowLevelOpError4() {
    // Unless the card refused this one too, and maybe tells of that only now.
    // A program can call this through A(AEh) at any time, so it counts once.
    int refused = g_mcWriteRefused;
    g_mcWriteRefused = 0;
    if (refused) {
        buLowLevelOpError1();
        return;
    }
    int deviceId = syscall_mcGetLastDevice();
    int port = deviceId >= 0 ? deviceId : deviceId + 15;
    port >>= 4;
    g_mcStatus[port] = MC_STATUS_ERROR4;

    if (g_buOperation[port] == 0) return;
    if (g_buOperation[port] == 3) {
        // With the first sector of a transfer, the error is not from in here,
        // and what went past the end of the file has no sector to replace.
        if ((g_buOpSectorStart[port] == g_buOpFirstSector[port]) ||
            (buRelativeToAbsoluteSector(port, g_buOpFile[port]->LBA, g_buOpSectorStart[port] - 1) == -1)) {
            g_mcStatus[port] = MC_STATUS_PENDING;
            buLowLevelOpCompleted();
            return;
        }
        // The current one can have failed as well.
        g_buOperation[port] = 5;
        s_buCurrentState[port] = 0;
        s_buBehind[port] = 1;
        g_mcStatus[port] = MC_STATUS_PENDING;
        if (syscall_cardInfoInternal(deviceId)) return;
    } else if (g_buOperation[port] == 5) {
        g_mcStatus[port] = MC_STATUS_PENDING;
        if (buReplacementStep(deviceId, port, 1)) return;
    }
    g_mcStatus[port] = MC_STATUS_ERROR4;
    buFinishAndTrigger(port, 0x8000);
}

int cardWriteTest(int deviceId) {
    int port = deviceId >= 0 ? deviceId : deviceId + 15;
    port >>= 4;
    g_buOperation[port] = 8;
    syscall_mcAllowNewCard();
    // Whatever the buffer holds.
    int ret = syscall_mcWriteSector(deviceId, 0x3f, g_buBuffer[port]);
    if (!ret) g_buOperation[port] = 0;
    return ret;
}

int buReadTOC(int deviceId) {
    int port = deviceId >= 0 ? deviceId : deviceId + 15;
    port >>= 4;
    g_buOperation[port] = 4;
    if (syscall_mcReadSector(deviceId, 0, g_buBuffer[port])) {
        g_buOperation[port] = 4;
        s_buCurrentState[port] = 1;
        return 1;
    } else {
        g_buOperation[port] = 0;
        return 0;
    }
}

static int filterInner(int state) { return state != 0x52; }
static int filterFirst(int state) { return state != 0x51; }

// Returns if there was a write in this call of buWriteTOC. Until there is, an
// error that the card reports is about a write before it, and says nothing about
// the directory. A good write ends it.
static int buWriteTOCInternal(int deviceId, struct JmpBuf *buf, int (*filter)(int), int *bitmap, int written) {
    int index = 0;
    int port = deviceId >= 0 ? deviceId : deviceId + 15;
    port >>= 4;
    uint8_t *buffer = g_buBuffer[port];
    int status;

    while (1) {
        if ((filter == NULL) || (filter(bitmap[index]) == 0)) {
            memcpy(buffer, &g_buDirEntries[port][index], sizeof(struct BuDirectoryEntry));
            buComputeSectorChecksum(buffer);
            if (!syscall_mcWriteSector(deviceId, index + 1, buffer)) psxlongjmp(buf, 1);
            status = mcWaitForStatusAndReturnIndex(port);
            if ((status != 0) && (written || (status != 4))) psxlongjmp(buf, 1);
            written = 1;
        }
        if (++index != 15) continue;
        if (!cardInfo(deviceId)) psxlongjmp(buf, 1);
        status = mcWaitForStatusAndReturnIndex(port);
        if ((status != 0) && (written || (status != 1))) psxlongjmp(buf, 1);
        return written;
    }
}

int buWriteTOC(int deviceId, int *bitmap) {
    struct JmpBuf buf;
    int gotError = psxsetjmp(&buf);
    if (!gotError) {
        int written = buWriteTOCInternal(deviceId, &buf, filterInner, bitmap, 0);
        buWriteTOCInternal(deviceId, &buf, filterFirst, bitmap, written);
        // so... no final block? (0x53)
    }

    return gotError != 0;
}

int buSetAutoFormat(int autoFormat) {
    int old = g_buAutoFormat;
    g_buAutoFormat = autoFormat;
    return old;
}
