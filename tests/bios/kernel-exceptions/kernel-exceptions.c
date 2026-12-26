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
#include "common/hardware/cdrom.h"
#include "common/hardware/hwregs.h"
#include "common/hardware/irq.h"
#include "common/hardware/pcsxhw.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

#define A0(i, ...) bioscall(0xa0, i, __VA_ARGS__, 0, 0, 0, 0)
#define B0(i, ...) bioscall(0xb0, i, __VA_ARGS__, 0, 0, 0, 0)
#define C0(i, ...) bioscall(0xc0, i, __VA_ARGS__, 0, 0, 0, 0)

// What the kernel does with an exception: the way through the priority chains,
// HookEntryInt and ReturnFromException, the exceptions nobody handles, the
// events of the default handler, and the registers of the program and of its
// threads. Every value is what the retail kernel gives. Needs no disc and no
// memory card.

// clang-format off

CESTER_BODY(
uint32_t bioscall(uint32_t table, uint32_t index, ...);
void trapBreak(void);
void trapOverflow(void);
void trapReserved(void);
void trapCoprocessor(void);
void trapLoad(void);
void trapStore(void);
void trapInterrupt(void);
void trapThread(void);
void otherThread(void);
void hookEntry(void);
int keepStackPointer(void);
int keepGlobalPointer(void);
void storeArguments(int, int, int, int);
extern uint32_t trapBreakAt[];
extern uint32_t trapOverflowAt[];
extern uint32_t trapReservedAt[];
extern uint32_t trapCoprocessorAt[];
extern uint32_t trapLoadAt[];
extern uint32_t trapStoreAt[];
extern uint32_t trapAfter[34];
extern uint32_t hookRegisters[32];
extern uint32_t elementStackPointer;
extern uint32_t elementGlobalPointer;
volatile uint32_t g_go;
volatile uint32_t g_otherThread;
volatile uint32_t g_mainThread;

// The table of tables at 0x100: pairs of an address and a size in bytes.
struct KernelTable { uint32_t address; uint32_t size; };
#define TABLES ((volatile struct KernelTable *)0x100)
#define A0TABLE ((volatile uint32_t *)0x200)
struct Evcb { uint32_t class; uint32_t status; uint32_t spec; uint32_t mode; uint32_t handler; uint32_t unused[2]; };
struct Tcb { uint32_t status; uint32_t mode; uint32_t gpr[32]; uint32_t epc; uint32_t hi; uint32_t lo; uint32_t sr; uint32_t cause; uint32_t unused[9]; };
struct Chained { struct Chained * next; void * handler; void * verifier; uint32_t padding; };
#define CURRENT (*(volatile struct Tcb * volatile *)TABLES[1].address)

static uint32_t statusRegister(void) {
    uint32_t sr;
    __asm__ volatile("mfc0 %0, $12\n\tnop" : "=r"(sr));
    return sr;
}

// Who was called: verifiers 1 to 4 of priorities 0 to 3, their handlers 11 to
// 14, the hook 5, A(40h) 6.
enum { HOOK = 5, UNRESOLVED = 6, SELF = 7, WRONG = 99 };
static int s_order[64];
static volatile int s_calls;
static volatile int s_logging = 1;
static void called(int which) { if (s_logging && (s_calls < 64)) s_order[s_calls++] = which; }
static int orderIs(const int * expected, int count) {
    if (s_calls != count) return 0;
    for (int i = 0; i < count; i++) if (s_order[i] != expected[i]) return 0;
    return 1;
}
#define ORDER(...) orderIs((const int[]){__VA_ARGS__}, sizeof((const int[]){__VA_ARGS__}) / sizeof(int))

static struct Chained s_elements[4];
static int s_answers[4];
static int s_leaveIn;
static int verified(int priority) {
    called(1 + priority);
    if (s_leaveIn == priority) {
        IREG = 0;
        B0(0x17, 0);
    }
    return s_answers[priority];
}
static void handled(int priority, int answer) { called(answer == s_answers[priority] ? 11 + priority : WRONG); }
static int verifier0(void) { return verified(0); }
static int verifier1(void) { return verified(1); }
static int verifier2(void) { return verified(2); }
static int verifier3(void) { return verified(3); }
static void handler0(int answer) { handled(0, answer); }
static void handler1(int answer) { handled(1, answer); }
static void handler2(int answer) { handled(2, answer); }
static void handler3(int answer) { handled(3, answer); }
static void addElements(int answer) {
    static void * const verifiers[] = {verifier0, verifier1, verifier2, verifier3};
    static void * const handlers[] = {handler0, handler1, handler2, handler3};
    s_leaveIn = -1;
    for (int i = 0; i < 4; i++) {
        s_answers[i] = answer;
        s_elements[i].verifier = verifiers[i];
        s_elements[i].handler = handlers[i];
        C0(0x02, i, &s_elements[i]);
    }
}
static void removeElements(void) {
    for (int i = 0; i < 4; i++) C0(0x03, i, &s_elements[i]);
}

static uint32_t s_jmpBuf[12];
static uint32_t s_hookStatus;
void hookCalled(void) {
    called(HOOK);
    s_hookStatus = statusRegister();
    // An interrupt that nobody acknowledges comes back forever.
    if (s_calls > 20) IMASK = 0;
}
static void addHook(void) {
    s_jmpBuf[0] = (uint32_t)hookEntry;
    for (int i = 1; i < 12; i++) s_jmpBuf[i] = i * 0x1010100;
    B0(0x19, s_jmpBuf);
}
static void removeHook(void) { B0(0x18, 0); }

// The registers but k0, after a program that had the values of traps.s in them.
static uint32_t knownValue(int i) {
    if (i == 29) return 0x29292928;
    return (i / 10 * 16 + i % 10) * 0x01010101;
}
static int changedRegisters(uint32_t ignored, uint32_t ignored2) {
    int changed = 0;
    for (uint32_t i = 1; i < 34; i++) {
        if ((i == 26) || (i == ignored) || (i == ignored2)) continue;
        if (trapAfter[i] != knownValue(i)) changed++;
    }
    return changed;
}

// A(40h) hangs for good, unless a program replaces it.
static uint32_t s_unresolvedEvent;
static int s_unresolved;
static int s_delivered;
static uint32_t s_cause;
static uint32_t s_epc;
static uint32_t s_answer;
static int s_return;
static uint32_t onUnresolved(void) {
    called(UNRESOLVED);
    s_unresolved++;
    s_delivered = B0(0x0b, s_unresolvedEvent);
    s_cause = CURRENT->cause;
    s_epc = CURRENT->epc;
    CURRENT->epc += 4;
    if (s_return) B0(0x17, 0);
    return s_answer;
}
// A debugger may have its own code in front of the kernel's: at the exception
// vector, or in the four free places of the handler, 40h bytes at 70h.
static uint32_t s_saved[20];
static volatile uint32_t * vectorWord(int i) {
    if (i < 4) return (volatile uint32_t *)0xa0000080 + i;
    uint32_t handler = ((volatile uint32_t *)B0(0x56, 0))[6];
    return (volatile uint32_t *)(handler | 0xa0000000) + 0x70 / 4 + i - 4;
}
static uint32_t s_savedUnresolved;
static uint32_t s_savedMask;
static void unresolvedStart(void) {
    s_unresolvedEvent = B0(0x08, 0xf0000010, 0x1000, 0x2000, 0);
    B0(0x0c, s_unresolvedEvent);
    s_unresolved = 0;
    s_calls = 0;
    s_savedMask = IMASK;
    IMASK = 0;
    for (int i = 0; i < 20; i++) s_saved[i] = *vectorWord(i);
    C0(0x07, 0);
    for (int i = 4; i < 20; i++) *vectorWord(i) = 0;
    s_savedUnresolved = A0TABLE[0x40];
    A0TABLE[0x40] = (uint32_t)onUnresolved;
    A0(0x44, 0);
}
static void unresolvedStop(void) {
    A0TABLE[0x40] = s_savedUnresolved;
    for (int i = 0; i < 20; i++) *vectorWord(i) = s_saved[i];
    A0(0x44, 0);
    IMASK = s_savedMask;
    B0(0x09, s_unresolvedEvent);
}

// GP0(1Fh) raises the GPU interrupt, which has no handler but the default one.
// GP1(02h) takes the request back. The system calls around it go through the
// first chain too, and are not logged.
static uint32_t s_pending;
static void gpuInterrupt(void) {
    uint32_t mask = IMASK;
    GPU_STATUS = 0x02000000;
    IREG = ~IRQ_GPU;
    IMASK = IRQ_GPU;
    s_calls = 0;
    s_logging = 0;
    leaveCriticalSection();
    s_logging = 1;
    GPU_DATA = 0x1f000000;
    for (volatile int i = 0; i < 1000; i++);
    s_logging = 0;
    enterCriticalSection();
    s_logging = 1;
    s_pending = IREG & IRQ_GPU;
    IMASK = mask;
    GPU_STATUS = 0x02000000;
}
static void done(void) {
    IREG = 0;
    leaveCriticalSection();
}

static uint32_t openEnabled(uint32_t class, uint32_t spec, uint32_t mode, void * handler) {
    uint32_t event = B0(0x08, class, spec, mode, handler);
    B0(0x0c, event);
    return event;
}
static int s_defaultEvent;
static int s_defaultPending;
static void defaultStart(uint32_t class, int irq, uint32_t * event) {
    *event = openEnabled(class, 0x1000, 0x2000, 0);
    C0(0x0d, irq, 1);
    enterCriticalSection();
    IREG = ~(1 << irq);
}
static void defaultStop(int irq, uint32_t event) {
    // Long enough for the drive.
    uint32_t mask = IMASK;
    IMASK = 1 << irq;
    leaveCriticalSection();
    s_defaultEvent = 0;
    for (int i = 0; (i < 200000) && !s_defaultEvent; i++) s_defaultEvent = B0(0x0b, event);
    enterCriticalSection();
    s_defaultPending = (IREG >> irq) & 1;
    IMASK = mask;
    C0(0x0d, irq, 0);
    B0(0x09, event);
}

static void go(void) { g_go = 1; }
static void timer2(void) {
    uint32_t mask = IMASK;
    COUNTERS[2].mode = 0;
    COUNTERS[2].target = 4000;
    IREG = ~IRQ_TIMER2;
    IMASK = IRQ_TIMER2;
    g_go = 0;
    // To the target once.
    COUNTERS[2].mode = 0x18;
    trapInterrupt();
    IMASK = mask;
    COUNTERS[2].mode = 0;
}

static struct Chained * firstOf(int priority) { return ((struct Chained **)TABLES[0].address)[priority * 2]; }
static int chainLength(int priority) {
    int count = 0;
    for (struct Chained * element = firstOf(priority); element && (count < 20); element = element->next) count++;
    return count;
}
)

// A debugger may have an element in the first chain too. SetConf makes the
// chains anew, with the kernel's own elements only.
CESTER_BEFORE_ALL(test_instance,
    enterCriticalSection();
    A0(0x9c, 16, 4, 0x801fff00);
)

// An exception that is neither an interrupt nor a system call delivers an event
// and calls A(40h). The kernel leaves the address of the instruction in the
// thread's block, so a program can step over it, or take the call back to it.
CESTER_TEST(unresolved_exceptions, test_instance,
    static void (* const traps[])(void) = {trapBreak, trapOverflow, trapReserved, trapCoprocessor, trapLoad, trapStore};
    static uint32_t * const at[] = {trapBreakAt, trapOverflowAt, trapReservedAt, trapCoprocessorAt, trapLoadAt, trapStoreAt};
    static const uint32_t causes[] = {9, 12, 10, 11, 4, 5};
    // The one that the trap itself loads.
    static const uint32_t own[] = {0, 3, 0, 0, 3, 3};
    int count[6];
    int delivered[6];
    int changed[6];
    uint32_t cause[6];
    uint32_t epc[6];
    unresolvedStart();
    s_return = 1;
    for (int i = 0; i < 6; i++) {
        s_unresolved = 0;
        s_delivered = 0;
        traps[i]();
        count[i] = s_unresolved;
        delivered[i] = s_delivered;
        cause[i] = (s_cause >> 2) & 31;
        epc[i] = s_epc;
        changed[i] = changedRegisters(own[i], 0);
    }
    unresolvedStop();
    for (int i = 0; i < 6; i++) {
        // The dynarec has no address errors, and the load gets its value.
        if ((i >= 4) && !count[4] && changed[4] && pcsx_present()) continue;
        cester_assert_int_eq(1, count[i]);
        cester_assert_int_eq(1, delivered[i]);
        cester_assert_uint_eq(causes[i], cause[i]);
        cester_assert_uint_eq((uint32_t)at[i], epc[i]);
        cester_assert_int_eq(0, changed[i]);
    }
)

// When A(40h) returns, the kernel goes on through the chains to the hook,
// whatever the answer was: the system call handler has no second function.
CESTER_TEST(unresolved_exception_goes_on, test_instance,
    int before[2];
    int order[2];
    unresolvedStart();
    addElements(0);
    addHook();
    s_return = 0;
    for (int i = 0; i < 2; i++) {
        s_answer = i;
        s_calls = 0;
        trapBreak();
        order[i] = ORDER(1, UNRESOLVED, 2, 3, 4, HOOK);
        before[i] = changedRegisters(0, 0);
    }
    s_return = 1;
    s_calls = 0;
    trapBreak();
    int left = ORDER(1, UNRESOLVED);
    removeHook();
    removeElements();
    unresolvedStop();
    cester_assert_true(order[0]);
    cester_assert_true(order[1]);
    cester_assert_int_eq(0, before[0]);
    cester_assert_int_eq(0, before[1]);
    cester_assert_true(left);
)

// A system call is over once its handler in priority 0 has run.
CESTER_TEST(system_calls_leave_the_chains, test_instance,
    uint32_t mask = IMASK;
    IMASK = 0;
    addElements(0);
    addHook();
    s_calls = 0;
    enterCriticalSection();
    leaveCriticalSection();
    int order = ORDER(1, 1);
    removeHook();
    removeElements();
    IMASK = mask;
    cester_assert_true(order);
)

// Address 0 has a copy of the exception vector, and Fade to Black reads
// the bytes of its second word through a null pointer: they are the address of
// the kernel's handler. That is C80h, and C50h on an SCPH-1000, so the byte at 5
// is 0Ch in both. The four places for a program's own
// code are 70h behind it.
CESTER_TEST(exception_vector_bytes, test_instance,
    uint32_t saved[8];
    uint8_t bytes[16];
    enterCriticalSection();
    for (int i = 0; i < 4; i++) {
        saved[i] = *(volatile uint32_t *)(0xa0000000 + i * 4);
        saved[4 + i] = *vectorWord(i);
    }
    C0(0x07, 0);
    for (int i = 0; i < 16; i++) bytes[i] = *(volatile uint8_t *)(0xa0000000 + i);
    for (int i = 0; i < 4; i++) {
        *(volatile uint32_t *)(0xa0000000 + i * 4) = saved[i];
        *vectorWord(i) = saved[4 + i];
    }
    A0(0x44, 0);
    uint32_t handler = ((volatile uint32_t *)B0(0x56, 0))[6];
    leaveCriticalSection();
    handler &= 0x1fffffff;
    cester_assert_true((handler == 0xc80) || (handler == 0xc50));
    static const uint8_t expected[16] = {0, 0, 0x1a, 0x3c, 0, 0x0c, 0x5a, 0x27, 8, 0, 0x40, 3, 0, 0, 0, 0};
    for (int i = 0; i < 16; i++) cester_assert_uint_eq(i == 4 ? handler & 0xff : expected[i], bytes[i]);
)

// The functions of an element may store their arguments where the caller has to
// leave room for them, as unoptimized code does. Nothing of the kernel's is
// there: rand's seed is what it was. The structure that B(18h) gives back has a
// stack pointer one word under the one of the elements.
CESTER_TEST(elements_may_store_their_arguments, test_instance,
    static struct Chained element;
    uint32_t structure[12];
    element.verifier = keepStackPointer;
    element.handler = storeArguments;
    uint32_t * original = (uint32_t *)B0(0x18, 0);
    for (int i = 0; i < 12; i++) structure[i] = original[i];
    C0(0x02, 0, &element);
    A0(0x30, 0x1234);
    enterCriticalSection();
    int number = A0(0x2f, 0);
    C0(0x03, 0, &element);
    leaveCriticalSection();
    cester_assert_int_eq(19915, number);
    cester_assert_uint_eq(elementStackPointer - 4, structure[1]);
)

// gp is the kernel's own in the functions of an element, not the program's. City
// of Lost Children (Spain) has an event function that uses it without setting it.
// The kernels with their handler at C50h, up to ROM version 2.0, have F440h.
CESTER_TEST(elements_get_the_gp_of_the_kernel, test_instance,
    static struct Chained element;
    element.verifier = keepGlobalPointer;
    element.handler = 0;
    elementGlobalPointer = 0x12345678;
    C0(0x02, 0, &element);
    enterCriticalSection();
    C0(0x03, 0, &element);
    leaveCriticalSection();
    uint32_t handler = ((volatile uint32_t *)B0(0x56, 0))[6] & 0x1fffffff;
    cester_assert_uint_eq(handler == 0xc50 ? 0xf440 : 0xf450, elementGlobalPointer);
)

// The hook gets the registers of its buffer, 1 in v0, and interrupts off.
CESTER_TEST(hook_registers, test_instance,
    C0(0x0d, 1, 1);
    addHook();
    gpuInterrupt();
    removeHook();
    C0(0x0d, 1, 0);
    done();
    cester_assert_true(ORDER(HOOK));
    cester_assert_uint_eq(1, hookRegisters[2]);
    cester_assert_uint_eq((uint32_t)hookEntry, hookRegisters[31]);
    cester_assert_uint_eq(s_jmpBuf[1], hookRegisters[29]);
    cester_assert_uint_eq(s_jmpBuf[2], hookRegisters[30]);
    for (int i = 0; i < 8; i++) cester_assert_uint_eq(s_jmpBuf[3 + i], hookRegisters[16 + i]);
    cester_assert_uint_eq(s_jmpBuf[11], hookRegisters[28]);
    cester_assert_uint_eq(0, s_hookStatus & 1);
)

// The verifiers of all four chains run, in the order of the priorities. One
// that answers something other than 0 gets its handler called with it, and that
// does not stop the others. Without a verifier the handler is not called.
CESTER_TEST(interrupts_go_through_every_chain, test_instance,
    C0(0x0d, 1, 1);
    addHook();
    addElements(0);
    gpuInterrupt();
    int none = ORDER(1, 2, 3, 4, HOOK);
    removeElements();
    addElements(0x1234);
    gpuInterrupt();
    int all = ORDER(1, 11, 2, 12, 3, 13, 4, 14, HOOK);
    s_elements[1].handler = 0;
    s_elements[2].verifier = 0;
    gpuInterrupt();
    int some = ORDER(1, 11, 2, 4, 14, HOOK);
    removeElements();
    removeHook();
    C0(0x0d, 1, 0);
    done();
    cester_assert_true(none);
    cester_assert_true(all);
    cester_assert_true(some);
)

CESTER_TEST(return_from_exception_skips_the_rest, test_instance,
    addHook();
    addElements(0);
    s_leaveIn = 1;
    gpuInterrupt();
    int order = ORDER(1, 2);
    removeElements();
    removeHook();
    done();
    cester_assert_true(order);
)

// The link to the next element is read after the call, and the kernel does not
// clear it when the element is taken out.
CESTER_BODY(
static struct Chained s_self;
static int removeSelf(void) {
    called(SELF);
    C0(0x03, 2, &s_self);
    return 0;
}
)
CESTER_TEST(a_verifier_can_remove_itself, test_instance,
    C0(0x0d, 1, 1);
    addHook();
    addElements(0);
    s_self.verifier = removeSelf;
    C0(0x02, 2, &s_self);
    gpuInterrupt();
    int first = ORDER(1, 2, SELF, 3, 4, HOOK);
    gpuInterrupt();
    int second = ORDER(1, 2, 3, 4, HOOK);
    removeElements();
    removeHook();
    C0(0x0d, 1, 0);
    done();
    cester_assert_true(first);
    cester_assert_true(second);
)

// Nobody acknowledges an interrupt on their own: it is still there after
// ReturnFromException, and everything runs again.
CESTER_TEST(interrupts_are_not_acknowledged, test_instance,
    uint32_t event = openEnabled(0xf0000002, 0x1000, 0x2000, 0);
    C0(0x0d, 1, 0);
    addHook();
    gpuInterrupt();
    int delivered = B0(0x0b, event);
    removeHook();
    done();
    B0(0x09, event);
    cester_assert_int_gt(s_calls, 20);
    cester_assert_uint_eq(IRQ_GPU, s_pending);
    cester_assert_int_eq(1, delivered);
)

// SetIrqAutoAck makes the default handler acknowledge, after its event.
CESTER_TEST(default_events_gpu, test_instance,
    uint32_t event;
    defaultStart(0xf0000002, 1, &event);
    GPU_STATUS = 0x02000000;
    GPU_DATA = 0x1f000000;
    defaultStop(1, event);
    GPU_STATUS = 0x02000000;
    done();
    cester_assert_int_eq(1, s_defaultEvent);
    cester_assert_int_eq(0, s_defaultPending);
)

CESTER_TEST(default_events_cdrom, test_instance,
    uint32_t event;
    int flag = A0(0x9e, 0, 0);
    defaultStart(0xf0000003, 2, &event);
    CDROM_REG0 = 1;
    CDROM_REG3 = 0x1f;
    CDROM_REG2 = 0x1f;
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_NOP;
    defaultStop(2, event);
    CDROM_REG0 = 1;
    CDROM_REG3 = 0x1f;
    CDROM_REG0 = 0;
    A0(0x9e, 0, flag);
    done();
    cester_assert_int_eq(1, s_defaultEvent);
    cester_assert_int_eq(0, s_defaultPending);
)

// DICR bit 15 raises the DMA interrupt without a transfer.
CESTER_TEST(default_events_dma, test_instance,
    uint32_t event;
    uint32_t control = DICR & 0x00ffffff;
    DICR = 0;
    defaultStart(0xf0000004, 3, &event);
    DICR = 0x8000;
    defaultStop(3, event);
    DICR = control;
    done();
    cester_assert_int_eq(1, s_defaultEvent);
    cester_assert_int_eq(0, s_defaultPending);
)

// Only the emulator: on a console, the serial port may be the one that the
// report goes out of.
CESTER_TEST(default_events_sio1, test_instance,
    uint32_t event;
    if (!pcsx_present()) return;
    defaultStart(0xf000000b, 8, &event);
    HW_U16(0x1f80105a) = 0x40;
    HW_U16(0x1f801058) = 0x4e;
    HW_U16(0x1f80105e) = 2;
    HW_U16(0x1f80105a) = 0x401;
    HW_U8(0x1f801050) = 0x55;
    defaultStop(8, event);
    HW_U16(0x1f80105a) = 0x40;
    done();
    cester_assert_int_eq(1, s_defaultEvent);
    cester_assert_int_eq(0, s_defaultPending);
)

// An interrupt changes no register of the program but k0, whether a timer's own
// handler ends it or it goes through to the default one.
CESTER_TEST(interrupts_keep_the_registers, test_instance,
    uint32_t event = openEnabled(0xf2000002, 2, 0x1000, go);
    leaveCriticalSection();
    int flag = C0(0x0a, 2, 1);
    timer2();
    int early = changedRegisters(0, 0);
    C0(0x0a, 2, 0);
    C0(0x0d, 6, 1);
    timer2();
    int late = changedRegisters(0, 0);
    C0(0x0d, 6, 0);
    C0(0x0a, 2, flag);
    B0(0x09, event);
    cester_assert_int_eq(0, early);
    cester_assert_int_eq(0, late);
)

// WaitEvent, for an event that an interrupt still has to bring.
CESTER_TEST(wait_event_waits, test_instance,
    uint32_t event = openEnabled(0xf2000003, 2, 0x2000, 0);
    uint32_t mask = IMASK;
    int flag = C0(0x0a, 3, 1);
    IREG = ~IRQ_VBLANK;
    B0(0x04, 3);
    leaveCriticalSection();
    B0(0x0b, event);
    int waited = B0(0x0a, event);
    B0(0x05, 3);
    IMASK = mask;
    C0(0x0a, 3, flag);
    B0(0x09, event);
    cester_assert_int_eq(1, waited);
)

// The callbacks of an event may use the event calls. DeliverEvent goes through
// the table once, and looks at each entry when it gets there.
CESTER_BODY(
static uint32_t s_nested[3];
static void onOuter(void) {
    called(1);
    B0(0x09, s_nested[0]);
    B0(0x07, 0xf4000005, 9);
    s_nested[2] = openEnabled(0xf4000005, 1, 0x2000, 0);
}
static void onInner(void) { called(2); }
static void onLast(void) { called(3); }
)
CESTER_TEST(event_callbacks_use_events, test_instance,
    s_nested[0] = openEnabled(0xf4000005, 1, 0x1000, onOuter);
    s_nested[1] = openEnabled(0xf4000005, 9, 0x1000, onInner);
    uint32_t last = openEnabled(0xf4000005, 1, 0x1000, onLast);
    s_calls = 0;
    B0(0x07, 0xf4000005, 1);
    int first = ORDER(1, 2, 3);
    int reused = s_nested[2] == s_nested[0];
    int ready = B0(0x0b, s_nested[2]);
    B0(0x09, s_nested[1]);
    B0(0x09, s_nested[2]);
    B0(0x09, last);
    cester_assert_true(first);
    cester_assert_true(reused);
    cester_assert_int_eq(0, ready);
)

// ChangeTh keeps every register of the old thread in its block, but the
// result: the old thread finds 1 in v0 when it runs again.
CESTER_TEST(threads_keep_their_registers, test_instance,
    uint32_t mask = IMASK;
    IMASK = 0;
    static uint32_t stack[64];
    uint32_t thread = B0(0x0e, otherThread, stack + 60, 0);
    volatile struct Tcb * block = (volatile struct Tcb *)TABLES[2].address + (thread & 0xffff);
    // OpenTh leaves the status register alone.
    enterCriticalSection();
    leaveCriticalSection();
    block->sr = CURRENT->sr;
    g_mainThread = (uint32_t)CURRENT;
    g_otherThread = (uint32_t)block;
    trapThread();
    uint32_t result = trapAfter[2];
    // a0 and a1 are the arguments of the system call.
    trapAfter[2] = knownValue(2);
    int changed = changedRegisters(4, 5);
    uint32_t kept[34];
    for (int i = 0; i < 32; i++) kept[i] = block->gpr[i];
    kept[32] = block->hi;
    kept[33] = block->lo;
    B0(0x0f, thread);
    IMASK = mask;
    cester_assert_uint_eq(1, result);
    cester_assert_int_eq(0, changed);
    for (int i = 1; i < 34; i++) {
        if ((i == 4) || (i == 5) || (i == 26)) continue;
        cester_assert_uint_eq(i == 2 ? 1 : 0x7e7e7e7e, kept[i]);
    }
)

// C(00h) puts the vertical blank and the three timers in a chain, in this
// order, stops the timers and turns their interrupts off. C(0Ch) puts the
// default handler in one, and forgets what SetIrqAutoAck said.
CESTER_TEST(enqueue_the_kernel_handlers, test_instance,
    struct Chained * nodes[4];
    struct Chained * again[4];
    uint32_t mask = IMASK;
    enterCriticalSection();
    int count = chainLength(1);
    if (count > 4) count = 4;
    for (int i = 0; i < count; i++) {
        nodes[i] = firstOf(1);
        C0(0x03, 1, nodes[i]);
    }
    int empty = chainLength(1);
    COUNTERS[1].target = 0x1234;
    COUNTERS[1].mode = 0x58;
    C0(0x0a, 1, 0);
    IMASK = 0x7ff;
    C0(0x00, 1);
    // The upper half is not there, and a console reads it as anything.
    uint32_t left = IMASK & 0xffff;
    IMASK = mask;
    uint32_t target = COUNTERS[1].target & 0xffff;
    uint32_t mode = COUNTERS[1].mode & 0x3ff;
    int length = chainLength(1);
    struct Chained * element = firstOf(1);
    for (int i = 0; (i < 4) && element; i++) {
        again[i] = element;
        element = element->next;
    }
    int flag = C0(0x0a, 1, 1);
    struct Chained * last = firstOf(3);
    C0(0x03, 3, last);
    int none = chainLength(3);
    C0(0x0d, 1, 1);
    int enqueued = C0(0x0c, 3);
    int one = chainLength(3);
    struct Chained * lastAgain = firstOf(3);
    addHook();
    gpuInterrupt();
    removeHook();
    done();
    cester_assert_int_eq(4, count);
    cester_assert_int_eq(0, empty);
    cester_assert_uint_eq(0x78e, left);
    cester_assert_uint_eq(0, target);
    cester_assert_uint_eq(0, mode);
    cester_assert_int_eq(4, length);
    for (int i = 0; i < 4; i++) cester_assert_ptr_equal(nodes[i], again[i]);
    cester_assert_int_eq(1, flag);
    cester_assert_int_eq(0, none);
    cester_assert_int_eq(0, enqueued);
    cester_assert_int_eq(1, one);
    cester_assert_ptr_equal(last, lastAgain);
    // Not acknowledged, so it came again and again.
    cester_assert_int_gt(s_calls, 20);
)

// _96_remove closes the kernel's five events, takes its two elements out of
// the first chain and returns with interrupts off. SetConf brings them back.
CESTER_TEST(remove_the_cdrom, test_instance,
    enterCriticalSection();
    A0(0x9c, 16, 4, 0x801fff00);
    uint32_t before = statusRegister();
    int withCd = chainLength(0);
    A0(0x72, 0);
    uint32_t after = statusRegister();
    int without = chainLength(0);
    int open = 0;
    for (int i = 0; i < 16; i++) open += ((volatile struct Evcb *)TABLES[4].address)[i].status != 0;
    A0(0x9c, 16, 4, 0x801fff00);
    cester_assert_uint_eq(0x401, before & 0x401);
    cester_assert_uint_eq(0, after & 0x401);
    cester_assert_int_eq(3, withCd);
    cester_assert_int_eq(1, without);
    cester_assert_int_eq(0, open);
)

// The verifiers and handlers of the drive, called without an interrupt.
CESTER_TEST(cdrom_verifiers_without_an_interrupt, test_instance,
    enterCriticalSection();
    IREG = ~(IRQ_CDROM | IRQ_DMA);
    int io = A0(0x90, 0);
    int dma = A0(0x91, 0);
    leaveCriticalSection();
    cester_assert_int_eq(0, io);
    cester_assert_int_eq(0, dma);
)

// SysInitMemory gives B(00h) another piece of memory to hand out.
CESTER_TEST(kernel_memory_elsewhere, test_instance,
    static uint32_t heap[64];
    C0(0x08, heap, sizeof(heap));
    uint32_t first = B0(0x00, 0x10);
    uint32_t second = B0(0x00, 0x10);
    enterCriticalSection();
    A0(0x9c, 16, 4, 0x801fff00);
    uint32_t back = B0(0x00, 0x10);
    B0(0x01, back);
    cester_assert_uint_eq((uint32_t)heap + 4, first);
    cester_assert_uint_eq((uint32_t)heap + 0x18, second);
    cester_assert_uint_eq(0xa000, back >> 16);
)
