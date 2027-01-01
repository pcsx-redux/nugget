/*

MIT License

Copyright (c) 2019 PCSX-Redux authors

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

#include "openbios/handlers/handlers.h"

#include <stdint.h>

#include "common/hardware/cop0.h"
#include "common/hardware/pcsxhw.h"
#include "common/kernel/openbios.h"
#include "common/psxlibc/ctype.h"
#include "common/psxlibc/setjmp.h"
#include "common/psxlibc/stdio.h"
#include "common/psxlibc/string.h"
#include "common/syscalls/syscalls.h"
#include "openbios/card/card.h"
#include "openbios/cdrom/cdrom.h"
#include "openbios/cdrom/filesystem.h"
#include "openbios/cdrom/helpers.h"
#include "openbios/cdrom/statemachine.h"
#include "openbios/charset/sjis.h"
#include "openbios/fileio/fileio.h"
#include "openbios/gpu/gpu.h"
#include "openbios/kernel/alloc.h"
#include "openbios/kernel/events.h"
#include "openbios/kernel/flushcache.h"
#include "openbios/kernel/globals.h"
#include "openbios/kernel/handlers.h"
#include "openbios/kernel/libcmisc.h"
#include "openbios/kernel/misc.h"
#include "openbios/kernel/psxexe.h"
#include "openbios/kernel/setjmp.h"
#include "openbios/kernel/threads.h"
#include "openbios/main/main.h"
#include "openbios/patches/patches.h"
#include "openbios/sio0/card.h"
#include "openbios/sio0/pad.h"
#include "openbios/sio0/sio0.h"
#include "openbios/tty/tty.h"

void unimplementedThunk() __attribute__((long_call));
void breakVector();
void exceptionVector();
extern volatile uint32_t __vector_00;
void exceptionHandler();
void A0Vector();
void B0Vector();
void C0Vector();
void OBHandler();

static void __inline__ installHandler(const uint32_t *src, uint32_t *dst) {
    for (unsigned i = 0; i < 4; i++) dst[i] = src[i];
}

void installKernelHandlers() {
    installHandler((uint32_t *)A0Vector, (uint32_t *)0xa0);
    installHandler((uint32_t *)B0Vector, (uint32_t *)0xb0);
    installHandler((uint32_t *)C0Vector, (uint32_t *)0xc0);
}

void unimplemented(uint32_t table, uint32_t call, uint32_t ra) {
    struct Thread *thread = __globals.processes[0].thread;
    // The dump is most useful when the kernel's memory is damaged, so this pointer may be, too.
    uint32_t offset = (uint32_t)thread - (uint32_t)__globals.threads;
    if ((offset >= __globals.threadBlockSize) || (offset % sizeof(struct Thread))) thread = __globals.threads;
    struct Registers *regs = &thread->registers;
    uint32_t badv;
    asm("mfc0 %0, $8\nnop\n" : "=r"(badv));
    psxprintf("=== Unimplemented %x:%x syscall from 0x%08x ===\r\n", table, call, ra);
    psxprintf("epc = 0x%08x - status = 0x%08x - cause = 0x%08x - badv = 0x%08x\r\n", regs->returnPC, regs->SR,
              regs->Cause, badv);
    psxprintf("r0 = 0x%08x - at = 0x%08x - v0 = 0x%08x - v1 = 0x%08x\r\n", regs->GPR.r[0], regs->GPR.r[1],
              regs->GPR.r[2], regs->GPR.r[3]);
    psxprintf("a0 = 0x%08x - a1 = 0x%08x - a2 = 0x%08x - a3 = 0x%08x\r\n", regs->GPR.r[4], regs->GPR.r[5],
              regs->GPR.r[6], regs->GPR.r[7]);
    psxprintf("t0 = 0x%08x - t1 = 0x%08x - t2 = 0x%08x - t3 = 0x%08x\r\n", regs->GPR.r[8], regs->GPR.r[9],
              regs->GPR.r[10], regs->GPR.r[11]);
    psxprintf("t4 = 0x%08x - t5 = 0x%08x - t6 = 0x%08x - t7 = 0x%08x\r\n", regs->GPR.r[12], regs->GPR.r[13],
              regs->GPR.r[14], regs->GPR.r[15]);
    psxprintf("s0 = 0x%08x - s1 = 0x%08x - s2 = 0x%08x - s3 = 0x%08x\r\n", regs->GPR.r[16], regs->GPR.r[17],
              regs->GPR.r[18], regs->GPR.r[19]);
    psxprintf("s4 = 0x%08x - s5 = 0x%08x - s6 = 0x%08x - s7 = 0x%08x\r\n", regs->GPR.r[20], regs->GPR.r[21],
              regs->GPR.r[22], regs->GPR.r[23]);
    psxprintf("t8 = 0x%08x - t9 = 0x%08x - k0 = 0x%08x - k1 = 0x%08x\r\n", regs->GPR.r[24], regs->GPR.r[25],
              regs->GPR.r[26], regs->GPR.r[27]);
    psxprintf("gp = 0x%08x - sp = 0x%08x - s8 = 0x%08x - ra = 0x%08x\r\n", regs->GPR.r[28], regs->GPR.r[29],
              regs->GPR.r[30], regs->GPR.r[31]);
    psxprintf("hi = 0x%08x - lo = 0x%08x\r\n", regs->GPR.r[32], regs->GPR.r[33]);
    psxprintf("=== halting ===\r\n");
    pcsx_debugbreak();
    while (1);
}

// The vector also goes to address 0, where a program that follows a NULL
// pointer reads it.
static void installExceptionHandler() {
    installHandler((uint32_t *)exceptionVector, (uint32_t *)0x80);
    volatile uint32_t *zero = &__vector_00;
    for (unsigned i = 0; i < 4; i++) zero[i] = ((uint32_t *)exceptionVector)[i];
}

#define EXCEPTION_STACK_SIZE 0x800

uint32_t g_exceptionStack[EXCEPTION_STACK_SIZE] __attribute__((aligned(8)));
// The functions of an element may store their four arguments in their caller's
// frame, at the stack pointer and up.
#define EXCEPTION_STACK_TOP (g_exceptionStack + EXCEPTION_STACK_SIZE - 4)
void *g_exceptionStackPtr = EXCEPTION_STACK_TOP;

struct JmpBuf *g_exceptionJmpBufPtr = NULL;
static struct JmpBuf defaultExceptionJmpBuf = {
    .ra = (uint32_t)returnFromException,
    // One word lower, as in the retail kernel. B(18h) hands this out.
    .sp = (uint32_t)(EXCEPTION_STACK_TOP - 1),
    .s8 = 0,
    .s0 = 0,
    .s1 = 0,
    .s2 = 0,
    .s3 = 0,
    .s4 = 0,
    .s5 = 0,
    .s6 = 0,
    .s7 = 0,
    .gp = 0,
};

static struct JmpBuf *setDefaultExceptionJmpBuf() { return g_exceptionJmpBufPtr = &defaultExceptionJmpBuf; }

static void setExceptionJmpBuf(struct JmpBuf *jmpBup) { g_exceptionJmpBufPtr = jmpBup; }

extern void *__ramA0table[0xc0];
void *B0table[0x60];
void *C0table[0x20];

static void __inline__ subPatchA0table(int src, int dst, int len) {
    while (len--) __ramA0table[dst++] = B0table[src++];
}

static void patchA0table() {
    subPatchA0table(0x32, 0x00, 10);
    subPatchA0table(0x3c, 0x3b, 4);
    // marking OpenBIOS' entry point
    *((uintptr_t *)(__ramA0table + 11)) |= 1;
}

static int clearFileError(struct File *file) {
    file->errno = PSXENOERR;
    return 0;
}

static void *getB0table();
static void *getC0table();

static __attribute__((section(".ramtext"))) void *wrapper_calloc(size_t nitems, size_t size) {
    uint8_t *ptr = user_malloc(nitems * size);
    // malloc has two ways to fail.
    if (!ptr || (ptr == (uint8_t *)-1)) return NULL;
    syscall_memset(ptr, 0, nitems * size);
    return ptr;
}

// A0-table variants that reproduce the retail C library, kept apart from the
// clean string.h/crt0 versions used elsewhere. Defined in libcmisc.c and libcstr.s.
int psxatoi(const char *s);
long psxatol(const char *s);
unsigned long strtoul(const char *nptr, char **endptr, int base);
int psxstrcmp(const char *s1, const char *s2);
int psxstrncmp(const char *s1, const char *s2, int n);
char *psxstrcat(char *dst, const char *src);
char *psxstrncat(char *dst, const char *src, int n);
char *psxstrcpy(char *dst, const char *src);
char *psxstrncpy(char *dst, const char *src, int n);
int psxstrlen(const char *s);
char *psxindex(const char *s, int c);
char *psxrindex(const char *s, int c);
int psxtoupper(int c);
int psxtolower(int c);
char *psxstrstr(const char *haystack, const char *needle);
void *psxmemcpy(void *dst, const void *src, int n);
void *psxmemmove(void *dst, const void *src, int n);
void *psxmemset(void *ptr, int c, int n);
void *psxbzeroA0(void *ptr, int n);
const void *psxmemchr(const void *s, int c, int n);
void psxqsort(char *base, int nmemb, size_t size, int (*compar)(const char *, const char *));

// The console output functions with the retail registers after them. Defined in
// fileio/consoleregs.s.
int user_write(int fd, const void *buffer, int size);
void user_putchar(int c);
void user_puts(const char *text);

// clang-format off

static const void *romA0table[0xc0] = {
    unimplementedThunk, unimplementedThunk, unimplementedThunk, unimplementedThunk, // 00
    unimplementedThunk, unimplementedThunk, unimplementedThunk, unimplementedThunk, // 04
    unimplementedThunk, unimplementedThunk, psxtodigit, OBHandler /*atof*/, // 08
    strtoul, strtol, psxabs, psxabs, // 0c
    psxatoi, psxatol, psxatob, psxsetjmp, // 10
    psxlongjmp, psxstrcat, psxstrncat, psxstrcmp, // 14
    psxstrncmp, psxstrcpy, psxstrncpy, psxstrlen, // 18
    psxindex, psxrindex, psxindex, psxrindex, // 1c
    psxstrpbrk, psxstrspn, psxstrcspn, psxstrtok, // 20
    // toupper/tolower (and isspace) keep the clean ASCII behaviour for 0x80..0xFF;
    // retail returns garbage read from around a table there, which is not a contract.
    psxstrstr, psxtoupper, psxtolower, psxbcopy, // 24
    psxbzeroA0, psxbcmp, psxmemcpy, psxmemset, // 28
    psxmemmove, psxbcmp, psxmemchr, psxrand, // 2c
    psxsrand, psxqsort, unimplementedThunk /*atof*/, user_malloc, // 30
    user_free, psxlsearch, psxbsearch, wrapper_calloc, // 34
    user_realloc, user_initheap, unimplementedThunk /*abort*/, unimplementedThunk, // 38
    unimplementedThunk, unimplementedThunk, unimplementedThunk, psxprintf, // 3c
    unimplementedThunk /*unresolved exception */, loadExeHeader, loadExe, exec, // 40
    flushCache, installKernelHandlers, GPU_dw, GPU_mem2vram, // 44
    GPU_send, GPU_cw, GPU_cwb, GPU_sendPackets, // 48
    GPU_abort, GPU_getStatus, GPU_sync, unimplementedThunk, // 4c
    unimplementedThunk, loadAndExec, unimplementedThunk, unimplementedThunk, // 50
    initCDRom, initBackupUnit, deinitCDRom, psxdummy, // 54
    psxdummy, psxdummy, psxdummy, dev_tty_init, // 58
    dev_tty_open, dev_tty_action, dev_tty_ioctl, dev_cd_open, // 5c
    dev_cd_read, psxdummy, dev_cd_firstFile, dev_cd_nextFile, // 60
    dev_cd_chdir, dev_bu_open, dev_bu_read, dev_bu_write, // 64
    dev_bu_close, dev_bu_firstFile, dev_bu_nextFile, dev_bu_erase, // 68
    dev_bu_undelete, dev_bu_format, dev_bu_rename, clearFileError, // 6c
    initBackupUnit, initCDRom, deinitCDRom, psxdummy, // 70
    psxdummy, psxdummy, psxdummy, psxdummy, // 74
    cdromSeekL, psxdummy, psxdummy, psxdummy, // 78
    cdromGetStatus, psxdummy, cdromRead, psxdummy, // 7c
    psxdummy, cdromSetMode, psxdummy, psxdummy, // 80
    psxdummy, psxdummy, psxdummy, psxdummy, // 84
    psxdummy, psxdummy, psxdummy, psxdummy, // 88
    psxdummy, psxdummy, psxdummy, psxdummy, // 8c
    cdromIOVerifier, cdromDMAVerifier, cdromIOHandler, cdromDMAHandler, // 90
    getLastCDRomError, cdromInnerInit, addCDRomDevice, addMemoryCardDevice, // 94
    addConsoleDevice, addDummyConsoleDevice, unimplementedThunk, unimplementedThunk, // 98
    setConfiguration, getConfiguration, setCDRomIRQAutoAck, setMemSize, // 9c
    warmBoot, unimplementedThunk, enqueueCDRomHandlers, dequeueCDRomHandlers, // a0
    cdromGetLBN, cdromBlockReading, cdromBlockGetStatus, buLowLevelOpCompleted, // a4
    buLowLevelOpError1, buLowLevelOpError2, buLowLevelOpError3, cardInfo, // a8
    buReadTOC, buSetAutoFormat, buLowLevelOpError4, cardWriteTest, // ac
    psxdummy, psxdummy, ioabortraw, psxdummy, // b0
    getSystemInfo, unimplementedThunk, unimplementedThunk, unimplementedThunk, // b4
    unimplementedThunk, unimplementedThunk, unimplementedThunk, unimplementedThunk, // b8
    unimplementedThunk, unimplementedThunk, unimplementedThunk, unimplementedThunk, // bc
};

void *B0table[0x60] = {
    kern_malloc, kern_free, initTimer, getTimer, // 00
    enableTimerIRQ, disableTimerIRQ, restartTimer, deliverEvent, // 04
    openEvent, closeEvent, waitEvent, testEvent, // 08
    enableEvent, disableEvent, openThread, closeThread, // 0c
    changeThread, unimplementedThunk, initPad, startPad, // 10
    stopPad, initPadHighLevel, readPadHighLevel, returnFromException, // 14
    setDefaultExceptionJmpBuf, setExceptionJmpBuf, unimplementedThunk, unimplementedThunk, // 18
    unimplementedThunk, unimplementedThunk, unimplementedThunk, unimplementedThunk, // 1c
    undeliverEvent, unimplementedThunk, unimplementedThunk, unimplementedThunk, // 20
    unimplementedThunk, unimplementedThunk, unimplementedThunk, unimplementedThunk, // 24
    unimplementedThunk, unimplementedThunk, unimplementedThunk, unimplementedThunk, // 28
    unimplementedThunk, unimplementedThunk, unimplementedThunk, unimplementedThunk, // 2c
    unimplementedThunk, unimplementedThunk, psxopen, psxlseek, // 30
    psxread, user_write, psxclose, psxioctl, // 34
    psxexit, isFileConsole, psxgetc, psxputc, // 38
    psxgetchar, user_putchar, psxgets, user_puts, // 3c
    psxchdir, format, firstFile, nextFile, // 40
    psxrename, psxerase, undelete, addDevice, // 44
    removeDevice, printInstalledDevices, initCard, startCard, // 48
    stopCard, cardInfoInternal, mcWriteSector, mcReadSector, // 4c
    mcAllowNewCard, Krom2RawAdd, unimplementedThunk, Krom2Offset, // 50
    getErrno, getError, getC0table, getB0table, // 54
    mcGetLastDevice, testDevice, unimplementedThunk, setSIO0AutoAck, // 58
    getCardStatus, waitCardStatus, unimplementedThunk, unimplementedThunk, // 5c
};

void *C0table[0x20] = {
    enqueueRCntIrqs, enqueueSyscallHandler, sysEnqIntRP, sysDeqIntRP, // 00
    getFreeEvCBSlot, getFreeTCBslot, exceptionHandler, installExceptionHandler, // 04
    kern_initheap, unimplementedThunk, setTimerAutoAck, unimplementedThunk, // 08
    enqueueIrqHandler, setIrqAutoAck, psxdummy, psxdummy, // 0c
    psxdummy, psxdummy, setupFileIO, reopenStdio, // 10
    psxdummy, cdevinput, cdevscan, circgetc, // 14
    circputc, ioAbortWithMsg, setDeviceStatus, installStdIo, // 18
    patchA0table, getDeviceStatus, unimplementedThunk, unimplementedThunk, // 1c
};

// clang-format on

extern struct BuildId __build_id;

extern uint32_t exceptionHandlerPatchSlot1[], exceptionHandlerPatchSlot2[], exceptionHandlerPatchSlot3[],
    exceptionHandlerPatchSlot4[];
/* The code cave, see psx-bios.ld and psx-bios-as-cart.ld. */
extern char __openbios_code_cave_start[], __openbios_code_cave_end[];

static uint32_t getOpenBiosApiVersionImpl() { return 1; }
static struct BuildId *getOpenBiosBuildIdImpl() { return &__build_id; }

/* OB 2: nonzero if this build has the debug monitor built in. */
static int getOpenBiosMonitorImpl() {
#if defined(OPENBIOS_MONITOR) || defined(OPENBIOS_H2X00_MONITOR)
    return 1;
#else
    return 0;
#endif
}

/* OB 3: put `lui at, %hi(fn) / ori at, at, %lo(fn) / jalr at / nop` into
   the exception handler's patch slot 1..4 if it is still four nops, then
   flush the i-cache. The slot runs with only at, v0, v1 and ra saved, k0
   pointing at the register frame. Returns 0 on success; nonzero, with
   nothing written, for a slot out of range or already taken. */
static int installOpenBiosExceptionSlotImpl(int slot, void (*fn)(void)) {
    uint32_t *s;
    switch (slot) {
        case 1:
            s = exceptionHandlerPatchSlot1;
            break;
        case 2:
            s = exceptionHandlerPatchSlot2;
            break;
        case 3:
            s = exceptionHandlerPatchSlot3;
            break;
        case 4:
            s = exceptionHandlerPatchSlot4;
            break;
        default:
            return -1;
    }
    uint32_t sr;
    __asm__ volatile("mfc0 %0, $12" : "=r"(sr));
    /* No exception may run the slot half-written. */
    __asm__ volatile("mtc0 %0, $12\n\tnop\n\tnop" : : "r"(sr & ~1u) : "memory");
    int ret = -2;
    if (!(s[0] | s[1] | s[2] | s[3])) {
        uint32_t e = (uint32_t)fn;
        s[0] = 0x3c010000 | (e >> 16);    /* lui  at, %hi(fn) */
        s[1] = 0x34210000 | (e & 0xffff); /* ori  at, at, %lo(fn) */
        s[2] = 0x0020f809;                /* jalr at */
        s[3] = 0;                         /* nop */
        flushCache();
        ret = 0;
    }
    __asm__ volatile("mtc0 %0, $12\n\tnop\n\tnop" : : "r"(sr) : "memory");
    return ret;
}

/* OB 4: a RAM range OpenBIOS never touches, for resident code loaded under
   it (the monitor's core). Returns its base, and its size in *size. */
static void *getOpenBiosCodeCaveImpl(uint32_t *size) {
    if (size) *size = __openbios_code_cave_end - __openbios_code_cave_start;
    return __openbios_code_cave_start;
}

/* Indices are ABI: append only. */
void *OBtable[] = {
    getOpenBiosApiVersionImpl,         // 0, API version 0
    getOpenBiosBuildIdImpl,            // 1, API version 0
    getOpenBiosMonitorImpl,            // 2, API version 1
    installOpenBiosExceptionSlotImpl,  // 3, API version 1
    getOpenBiosCodeCaveImpl,           // 4, API version 1
};

void *getB0table() {
    uint32_t ra;
    __asm__ volatile("move %0, $ra" : "=r"(ra));
    return patch_hook((uint32_t *)ra, PATCH_TABLE_B0, B0table);
}

void *getC0table() {
    uint32_t ra;
    __asm__ volatile("move %0, $ra" : "=r"(ra));
    return patch_hook((uint32_t *)ra, PATCH_TABLE_C0, C0table);
}

/* This is technically all done by our crt0, but since there's
   logic that relies on this being a thing, we're repeating
   this code here too. We should have better code for these
   however, instead of memcpy and memset. */
extern uint32_t __data_start;
extern uint32_t __rom_data_start;
extern uint32_t __data_len;
extern uint32_t __bss_start;
extern uint32_t __bss_len;
#ifdef OPENBIOS_PACKED_DATA
void unpackData();
#endif
void copyDataAndInitializeBSS() {
    /* This part is technically a chicken-and-egg problem.
       We can't rely on the code to already exist in RAM,
       so we have to do this in ROM, which will be slower. */
#ifdef OPENBIOS_PACKED_DATA
    const uint32_t status = readCOP0Status();
    // At a warm boot, the i-cache can still have a program that ran at 0x80030000.
    flushCache();
    unpackData();
    writeCOP0Status(status);
#else
    memcpy(&__data_start, &__rom_data_start, __data_len);
#endif
    clearWatchdog();
    /* The original code does this step by jumping into 0x500.
       Likely the intend being that there's a faster memset at
       this location, for the specific purpose of handling
       a memset using the i-cache. We can tune this later. */
    memset(&__bss_start, 0, __bss_len);
}

/* This also could be handled by the crt0, by putting the
   A0 table into the proper data section, but in the
   spirit of doing exactly what the original code does,
   we're going to do it manually instead. */
void copyA0table() { memcpy(&__ramA0table, romA0table, sizeof(romA0table)); }
