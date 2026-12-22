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
#include "common/kernel/events.h"
#include "common/kernel/threads.h"
#include "common/psxlibc/handlers.h"
#include "common/psxlibc/setjmp.h"
#include "common/syscalls/syscalls.h"

// The calls syscalls.h has no wrapper for, or declares without the return
// value this test looks at.
#define KERNEL_CALL(name, table, number, ret, ...) \
    NUGGET_BIOS_THUNK(kobj_##name, table, number)  \
    NUGGET_BIOS_EXTERN ret __nugget_bios_kobj_##name(__VA_ARGS__);

KERNEL_CALL(returnsZero, 0xa0, 0x57, uint32_t, void)
KERNEL_CALL(setConf, 0xa0, 0x9c, void, uint32_t events, uint32_t threads, uint32_t stack)
KERNEL_CALL(getConf, 0xa0, 0x9d, void, uint32_t* events, uint32_t* threads, uint32_t* stack)
KERNEL_CALL(getSystemInfo, 0xa0, 0xb4, uint32_t, uint32_t index)
KERNEL_CALL(waitEvent, 0xb0, 0x0a, int, uint32_t event)
KERNEL_CALL(disableEvent, 0xb0, 0x0d, int, uint32_t event)
KERNEL_CALL(openTh, 0xb0, 0x0e, uint32_t, uint32_t pc, uint32_t sp, uint32_t gp)
KERNEL_CALL(closeTh, 0xb0, 0x0f, int, uint32_t thread)
KERNEL_CALL(changeTh, 0xb0, 0x10, int, uint32_t thread)
KERNEL_CALL(initPad, 0xb0, 0x12, int, void* buf1, uint32_t size1, void* buf2, uint32_t size2)
KERNEL_CALL(startPad, 0xb0, 0x13, int, void)
KERNEL_CALL(padInit2, 0xb0, 0x15, int, uint32_t type, uint32_t* dest, int unused1, int unused2)
KERNEL_CALL(unusedB24, 0xb0, 0x24, uint32_t, void)
KERNEL_CALL(lseek, 0xb0, 0x33, int, int fd, int offset, int whence)
KERNEL_CALL(ioctl, 0xb0, 0x37, int, int fd, int cmd, int arg)
KERNEL_CALL(isatty, 0xb0, 0x39, int, int fd)
KERNEL_CALL(cd, 0xb0, 0x40, int, const char* name)
KERNEL_CALL(format, 0xb0, 0x41, int, const char* name)
KERNEL_CALL(rename, 0xb0, 0x44, int, const char* from, const char* to)
KERNEL_CALL(erase, 0xb0, 0x45, int, const char* name)
KERNEL_CALL(undelete, 0xb0, 0x46, int, const char* name)
KERNEL_CALL(initCard, 0xb0, 0x4a, int, int pads)
KERNEL_CALL(startCard, 0xb0, 0x4b, int, void)
KERNEL_CALL(stopCard, 0xb0, 0x4c, int, void)
KERNEL_CALL(cardInfo, 0xb0, 0x4d, int, int port)
KERNEL_CALL(getErrno, 0xb0, 0x54, int, void)
KERNEL_CALL(getError, 0xb0, 0x55, int, int fd)
KERNEL_CALL(getC0Table, 0xb0, 0x56, uint32_t*, void)
KERNEL_CALL(getB0Table, 0xb0, 0x57, uint32_t*, void)
KERNEL_CALL(testDevice, 0xb0, 0x59, int, const char* name)
KERNEL_CALL(returnsZeroC, 0xc0, 0x0e, uint32_t, void)
#define K(name) __nugget_bios_kobj_##name

#define LOG ramsyscall_printf
#define A0_TABLE ((volatile uint32_t*)0x200)
#define PHYS(p) ((uint32_t)(p) & 0x1fffffff)

// The table of tables at 100h: a base and a size in bytes per kind of block.
enum { T_EXCB, T_PCB, T_TCB, T_3, T_EVCB, T_5, T_6, T_7, T_FCB, T_9, T_DCB, T_COUNT };
struct KernelTable {
    uint32_t base, size;
};
#define TABLES ((volatile struct KernelTable*)0x100)

struct EvCB {
    uint32_t class_, status, spec, mode, func, unused[2];
};
struct FCB {
    uint32_t status, port, address, length, position, flags, error, device, size, lba, number;
};
struct DCB {
    uint32_t name, flags, blockSize, longName, calls[16];
};

#define EVCBS ((volatile struct EvCB*)TABLES[T_EVCB].base)
#define EVCB_COUNT (TABLES[T_EVCB].size / sizeof(struct EvCB))
#define TCBS ((volatile struct Thread*)TABLES[T_TCB].base)
#define TCB_COUNT (TABLES[T_TCB].size / sizeof(struct Thread))
#define CURRENT_TCB (((volatile struct Process*)TABLES[T_PCB].base)->thread)
#define FCBS ((volatile struct FCB*)TABLES[T_FCB].base)
#define DCBS ((volatile struct DCB*)TABLES[T_DCB].base)
// The retail table has 10 entries, see table_of_tables. OpenBIOS keeps the end
// address of its 10 where the retail kernel has the size.
#define DCB_COUNT 10u

static uint32_t s_zeroAtStart[4];

static inline uint32_t getSR() {
    uint32_t r;
    __asm__ volatile("mfc0 %0, $12\n\tnop" : "=r"(r));
    return r;
}
static inline void setSR(uint32_t v) { __asm__ volatile("mtc0 %0, $12\n\tnop\n\tnop\n\tnop" : : "r"(v) : "memory"); }

// I_MASK and I_STAT have 11 bits; above bit 15 a read returns bus leftovers.
static inline uint32_t getMask() { return IMASK & 0x7ff; }

static int streq(const char* a, const char* b) {
    if (!a || !b) return 0;
    while (*a && *a == *b) a++, b++;
    return *a == *b;
}

// SCPH-1000 has the first kernel (CEX-1000), without GetSystemInfo.
static int hasGetSystemInfo() { return A0_TABLE[0xb4] != 0; }

// ---- events

static uint32_t evStatus(uint32_t handle) { return EVCBS[handle & 0xffff].status; }

static uint32_t freeEvents() {
    uint32_t n = 0;
    for (uint32_t i = 0; i < EVCB_COUNT; i++) {
        if (EVCBS[i].status == 0) n++;
    }
    return n;
}

static void dumpEvents() {
    for (uint32_t i = 0; i < EVCB_COUNT; i++) {
        volatile struct EvCB* e = &EVCBS[i];
        if (e->status) {
            LOG("  EvCB %d class=%08x status=%04x spec=%04x mode=%04x func=%08x\n", i, e->class_, e->status, e->spec,
                e->mode, e->func);
        }
    }
}

static volatile uint32_t s_callbacks;
static void eventCallback() { s_callbacks++; }

// ---- syscalls

struct SyscallRegs {
    uint32_t srIn, srOut;
    uint32_t changed;  // one bit per register number, only those listed below
    uint32_t v0;
};

// Issues a syscall with a marker in every caller-saved register and reports
// the ones that came back different. srIn is loaded right before it.
void kobj_syscall(uint32_t a0, uint32_t sr, uint32_t* out);
__asm__(
    ".pushsection .text.kobj_syscall,\"ax\",@progbits\n"
    ".set push\n.set noreorder\n.set noat\n"
    ".type kobj_syscall, @function\n"
    "kobj_syscall:\n"
    "    addiu $sp, $sp, -24\n"
    "    sw    $s0, 16($sp)\n"
    "    sw    $ra, 20($sp)\n"
    "    move  $s0, $a2\n"
    "    lui   $at, 0x5a01\n"
    "    lui   $v0, 0x5a02\n"
    "    lui   $v1, 0x5a03\n"
    "    lui   $a2, 0x5a06\n"
    "    lui   $a3, 0x5a07\n"
    "    lui   $t0, 0x5a08\n"
    "    lui   $t1, 0x5a09\n"
    "    lui   $t2, 0x5a0a\n"
    "    lui   $t3, 0x5a0b\n"
    "    lui   $t4, 0x5a0c\n"
    "    lui   $t5, 0x5a0d\n"
    "    lui   $t6, 0x5a0e\n"
    "    lui   $t7, 0x5a0f\n"
    "    lui   $t8, 0x5a18\n"
    "    lui   $t9, 0x5a19\n"
    "    mtc0  $a1, $12\n"
    "    lui   $a1, 0x5a05\n"
    "    nop\n"
    "    nop\n"
    "    syscall\n"
    "    sw    $at, 4($s0)\n"
    "    sw    $v0, 8($s0)\n"
    "    sw    $v1, 12($s0)\n"
    "    sw    $a0, 16($s0)\n"
    "    sw    $a1, 20($s0)\n"
    "    sw    $a2, 24($s0)\n"
    "    sw    $a3, 28($s0)\n"
    "    sw    $t0, 32($s0)\n"
    "    sw    $t1, 36($s0)\n"
    "    sw    $t2, 40($s0)\n"
    "    sw    $t3, 44($s0)\n"
    "    sw    $t4, 48($s0)\n"
    "    sw    $t5, 52($s0)\n"
    "    sw    $t6, 56($s0)\n"
    "    sw    $t7, 60($s0)\n"
    "    sw    $t8, 96($s0)\n"
    "    sw    $t9, 100($s0)\n"
    "    mfc0  $v0, $12\n"
    "    lw    $ra, 20($sp)\n"
    "    sw    $v0, 0($s0)\n"
    "    lw    $s0, 16($sp)\n"
    "    jr    $ra\n"
    "    addiu $sp, $sp, 24\n"
    ".set pop\n.popsection\n");

static struct SyscallRegs doSyscall(uint32_t number, uint32_t srIn) {
    static uint32_t out[32];
    struct SyscallRegs r;
    uint32_t sr = getSR();
    kobj_syscall(number, srIn, out);
    setSR(sr);
    r.srIn = srIn;
    r.srOut = out[0];
    r.v0 = out[2];
    r.changed = 0;
    for (uint32_t i = 1; i < 26; i++) {
        if (i >= 16 && i < 24) continue;
        if (out[i] != (i == 4 ? number : (0x5a000000 | (i << 16)))) {
            r.changed |= 1 << i;
        }
    }
    return r;
}

// ---- interrupt chains

#define CHAIN_MAX 12
struct Chain {
    uint32_t count;
    volatile struct HandlerInfo* nodes[CHAIN_MAX];
};

static volatile struct HandlersStorage* chainHead(uint32_t prio) {
    return (volatile struct HandlersStorage*)TABLES[T_EXCB].base + prio;
}

static struct Chain walkChain(uint32_t prio) {
    struct Chain c = {0};
    volatile struct HandlerInfo* n = chainHead(prio)->first;
    while (n && c.count < CHAIN_MAX) {
        c.nodes[c.count++] = n;
        n = n->next;
    }
    return c;
}

static void dumpChains(const char* when) {
    for (uint32_t p = 0; p < 4; p++) {
        struct Chain c = walkChain(p);
        LOG("  %s prio %d: %d element(s), word 4 of the ExCB %08x\n", when, p, c.count, chainHead(p)->padding);
        for (uint32_t i = 0; i < c.count; i++) {
            LOG("    %08x: next=%08x second=%08x first=%08x pad=%08x\n", c.nodes[i], c.nodes[i]->next,
                c.nodes[i]->handler, c.nodes[i]->verifier, c.nodes[i]->padding);
        }
    }
}

static volatile uint32_t s_firstCalls, s_firstReturn, s_secondCalls, s_secondArg;
static int probeFirst() {
    s_firstCalls++;
    return s_firstReturn;
}
static void probeSecond(int v) {
    s_secondCalls++;
    s_secondArg = v;
}

// Head of priority 3, so it sees every interrupt that reaches DefInt, and
// masks everything on the third one: an interrupt nobody acknowledges would
// otherwise be taken for ever.
static volatile uint32_t s_limiterCalls;
static int limiter() {
    if (++s_limiterCalls >= 3) IMASK = 0;
    return 0;
}

struct IrqRun {
    int oldFlag;       // what ChangeClearRCnt returned
    uint32_t reached;  // how many times DefInt's chain ran, 3 at most
    uint32_t pending;  // the interrupt's I_STAT bit afterwards
    int rcnt, defInt, tmr2Class;
};

// Raises one interrupt, IRQ0 for t = 3 and the timer's for t = 0 to 2, with
// the kernel's flags set as asked, and reports what the default handlers did.
static struct IrqRun raiseIrq(uint32_t t, int clearFlag, int autoAck) {
    struct IrqRun r;
    static struct HandlerInfo limit;
    static const uint32_t defIntClass[4] = {0xf0000005, 0xf0000006, 0xf0000006, 0xf0000001};
    uint32_t irq = t == 3 ? 0 : 4 + t;
    uint32_t bit = 1 << irq;
    uint32_t mask = getMask();
    uint32_t sr = getSR();
    enterCriticalSection();
    IMASK = 0;
    limit.next = 0;
    limit.handler = 0;
    limit.verifier = limiter;
    s_limiterCalls = 0;
    uint32_t evR = syscall_openEvent(0xf2000000 | t, 2, 0x2000, 0);
    uint32_t evD = syscall_openEvent(defIntClass[t], 0x1000, 0x2000, 0);
    uint32_t ev7 = syscall_openEvent(0xf0000007, 0x1000, 0x2000, 0);
    syscall_enableEvent(evR);
    syscall_enableEvent(evD);
    syscall_enableEvent(ev7);
    r.oldFlag = syscall_setTimerAutoAck(t, clearFlag);
    syscall_setIrqAutoAck(irq, autoAck);
    syscall_sysEnqIntRP(3, &limit);
    if (t < 3) {
        HW_U16(0x1f801104 + t * 16) = 0;
        HW_U16(0x1f801108 + t * 16) = 0x400;
    }
    IREG = 0;
    IMASK = bit;
    // One shot: an interrupt at the target, and no second one.
    if (t < 3) HW_U16(0x1f801104 + t * 16) = 0x0010;
    leaveCriticalSection();
    for (volatile uint32_t i = 0; i < 300000 && EVCBS[evR & 0xffff].status == 0x2000; i++);
    for (volatile uint32_t i = 0; i < 2000; i++);
    enterCriticalSection();
    IMASK = 0;
    r.pending = IREG & bit;
    if (t < 3) HW_U16(0x1f801104 + t * 16) = 0;
    IREG = ~bit;
    r.reached = s_limiterCalls;
    r.rcnt = syscall_testEvent(evR);
    r.defInt = syscall_testEvent(evD);
    r.tmr2Class = syscall_testEvent(ev7);
    syscall_sysDeqIntRP(3, &limit);
    syscall_setIrqAutoAck(irq, 0);
    syscall_setTimerAutoAck(t, r.oldFlag);
    syscall_closeEvent(evR);
    syscall_closeEvent(evD);
    syscall_closeEvent(ev7);
    IMASK = mask;
    setSR(sr);
    LOG("  irq t=%d clearFlag=%d autoAck=%d: oldFlag=%d reached=%d pending=%x rcntEvent=%d defIntEvent=%d "
        "F0000007h=%d\n",
        t, clearFlag, autoAck, r.oldFlag, r.reached, r.pending, r.rcnt, r.defInt, r.tmr2Class);
    return r;
}

// ---- threads

#define THREAD_MAIN (0xff000000 | (((uint32_t)CURRENT_TCB - TABLES[T_TCB].base) / sizeof(struct Thread)))

// What the new thread found in its registers.
volatile uint32_t kobj_threadRegs[8];
static volatile uint32_t s_threadBack, s_threadRuns;
static uint32_t s_threadStack[256];
void kobj_threadEntry();
void kobj_threadMain() {
    s_threadRuns++;
    while (1) kobj_threadRegs[7] = K(changeTh)(s_threadBack);
}
__asm__(
    ".pushsection .text.kobj_threadEntry,\"ax\",@progbits\n"
    ".set push\n.set noreorder\n"
    ".type kobj_threadEntry, @function\n"
    ".global kobj_threadEntry\n"
    "kobj_threadEntry:\n"
    "    lui   $t1, %hi(kobj_threadRegs)\n"
    "    addiu $t1, %lo(kobj_threadRegs)\n"
    "    sw    $t0, 0($t1)\n"
    "    sw    $sp, 4($t1)\n"
    "    sw    $fp, 8($t1)\n"
    "    sw    $gp, 12($t1)\n"
    "    sw    $s0, 16($t1)\n"
    "    sw    $a0, 20($t1)\n"
    "    j     kobj_threadMain\n"
    "    nop\n"
    ".set pop\n.popsection\n");

static uint32_t freeThreads() {
    uint32_t n = 0;
    for (uint32_t i = 0; i < TCB_COUNT; i++) {
        if (TCBS[i].flags == 0x1000) n++;
    }
    return n;
}

// ---- files

static volatile struct DCB* findDevice(const char* name) {
    for (uint32_t i = 0; i < DCB_COUNT; i++) {
        if (DCBS[i].name && streq((const char*)DCBS[i].name, name)) return &DCBS[i];
    }
    return 0;
}

static int freeHandle() {
    for (int i = 0; i < 16; i++) {
        if (!FCBS[i].status) return i;
    }
    return -1;
}

// An open handle on a device without going through its open(), which would
// need a disc or a card.
static void forgeFile(int fd, volatile struct DCB* dev, uint32_t position, uint32_t size) {
    volatile struct FCB* f = &FCBS[fd];
    f->status = 1;
    f->port = 0;
    f->position = position;
    f->flags = dev->flags;
    f->error = 0;
    f->device = (uint32_t)dev;
    f->size = size;
}

static void copyWords(volatile void* dst, const volatile void* src, uint32_t bytes) {
    volatile uint32_t* d = dst;
    const volatile uint32_t* s = src;
    for (uint32_t i = 0; i < bytes / 4; i++) d[i] = s[i];
}

// Sets the error word to 9, so the case that follows has to change it.
static void primeErrno() { syscall_close(-1); }

static struct JmpBuf s_abortBuf;
static volatile uint32_t s_abortCalls, s_abortParam, s_abortReturns;
// Stands in for _ioabort_raw(param).
static void abortRawHook(uint32_t param) {
    s_abortCalls++;
    s_abortParam = param;
    if (!s_abortReturns) syscall_longjmp(&s_abortBuf, 1);
}
// Stands in for longjmp(buf, param): the first kernel's _ioabort calls it.
static uint32_t s_realLongjmp;
static void longjmpHook(uint32_t buf, uint32_t param) {
    if (buf == (uint32_t)&s_abortBuf) ((void (*)(uint32_t, uint32_t))s_realLongjmp)(buf, param);
    abortRawHook(param);
}

static uint32_t tableMarker() { return 0x600dca11; }
