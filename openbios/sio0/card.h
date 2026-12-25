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

#pragma once

#include <stdint.h>

int initCard(int padStarted);
int startCard();
int stopCard();
uint8_t getCardStatus(int port);
uint8_t waitCardStatus(int port);

void mcResetStatus(int port);
int mcWaitForStatus(int port);
int mcWaitForStatusAndReturnIndex(int port);
void mcAllowNewCard();
int mcGetLastDevice();
int mcReadSector(int deviceId, int sector, uint8_t* buffer);
int mcWriteSector(int deviceId, int sector, uint8_t* buffer);
int cardInfoInternal(int deviceId);

// internals
int mcReadHandler();
int mcWriteHandler();
int mcInfoHandler();
extern int g_mcOperation;
extern int g_mcPortFlipping;
extern uint8_t* g_mcUserBuffers[2];
extern uint32_t g_mcChecksum[2];
extern int g_mcSector[2];
extern int g_mcDeviceId[2];
extern int g_mcActionInProgress;
extern uint8_t g_mcFlags[2];
// A bit for each slot that lets a new card through. The end of a command clears
// both, unless the bit is only for the other slot and that one has a command in
// progress. It must not wait for a later one, the card can be another by then.
extern uint8_t g_skipErrorOnNewCard;
static inline int __attribute__((always_inline)) mcIsNewCardAllowed(int port) {
    return (g_skipErrorOnNewCard >> port) & 1;
}
static inline void __attribute__((always_inline)) mcEndNewCard(int port) {
    if (mcIsNewCardAllowed(port) || (g_mcFlags[1 - port] & 1)) g_skipErrorOnNewCard = 0;
}
extern int g_mcPortFlipping;
extern int g_mcLastPort;
extern int g_mcGotError;
extern int g_mcFastTrackActive;

// How the last command of each slot ended. The other slot can have a transfer in
// the background, so whoever waits for a command looks at its own slot only.
enum {
    MC_STATUS_PENDING = 0,
    MC_STATUS_SUCCESS = 1,
    MC_STATUS_ERROR1 = 2,
    MC_STATUS_ERROR2 = 3,
    MC_STATUS_ERROR3 = 4,
    MC_STATUS_ERROR4 = 5,
};
extern int g_mcStatus[2];
// The event that told of a failed background transfer in each slot, or 0. The
// program may not have seen it yet, so calls for the other slot leave it alone.
extern volatile uint32_t g_mcUnseenError[2];
// If the card refused the write that also came with the error of the one before.
extern uint8_t g_mcWriteRefused;

extern int g_mcHandlerDelayPatch;
extern int g_mcCardInfoPatchActivated;
