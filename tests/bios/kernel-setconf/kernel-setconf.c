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

#include "common/hardware/hwregs.h"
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

// The kernel's own objects: events, threads, handler chains, kernel memory,
// and SetConf, which rebuilds them all. Every value is what the retail kernel
// gives. Needs no disc and no memory card.

// clang-format off

CESTER_BODY(
uint32_t bioscall(uint32_t table, uint32_t index, ...);
uint32_t rawSyscall(uint32_t number, uint32_t v0);

// The table of tables at 0x100: pairs of an address and a size in bytes.
struct KernelTable { uint32_t address; uint32_t size; };
#define TABLES ((volatile struct KernelTable *)0x100)
#define CHAINS TABLES[0]
#define PROCESSES TABLES[1]
#define THREADS TABLES[2]
#define EVENTS TABLES[4]
#define A0TABLE ((volatile uint32_t *)0x200)

struct Evcb { uint32_t class; uint32_t status; uint32_t spec; uint32_t mode; uint32_t handler; uint32_t unused[2]; };
struct Tcb { uint32_t status; uint32_t mode; uint32_t gpr[32]; uint32_t epc; uint32_t hi; uint32_t lo; uint32_t sr; uint32_t cause; uint32_t unused[9]; };
struct Chained { struct Chained * next; void * handler; void * verifier; uint32_t padding; };

static const uint32_t CLASS = 0xf4000001;
static const uint32_t SPEC = 4;
static const uint32_t NONE = 0xffffffff;

static volatile struct Evcb * evcb(uint32_t event) { return (struct Evcb *)EVENTS.address + (event & 0xffff); }
static volatile struct Tcb * tcb(uint32_t thread) { return (struct Tcb *)THREADS.address + (thread & 0xffff); }
static uint32_t openEvent(uint32_t spec, uint32_t mode, void * handler) { return B0(0x08, CLASS, spec, mode, handler); }
static void deliver(uint32_t spec) { B0(0x07, CLASS, spec); }
static void undeliver(uint32_t spec) { B0(0x20, CLASS, spec); }

static int s_order[4];
static int s_calls;
static void called(int which) { s_order[s_calls & 3] = which; s_calls++; }
static void callbackA(void) { called(1); }
static void callbackB(void) { called(2); }

static uint32_t s_stack[256] __attribute__((aligned(8)));
static volatile int s_turns;
static volatile uint32_t s_changeReturned;
static void threadEntry(void) {
    while (1) {
        s_turns++;
        uint32_t returned = B0(0x10, 0xff000000);
        s_changeReturned = returned;
    }
}
static uint32_t openThread(void) { return B0(0x0e, threadEntry, s_stack + 240, 0x1234); }

// How many more events and threads can be opened, all of them closed again.
static int freeEvents(void) {
    uint32_t events[80];
    int count = 0;
    while (count < 80) {
        events[count] = openEvent(SPEC, 0x2000, 0);
        if (events[count] == NONE) break;
        count++;
    }
    for (int i = 0; i < count; i++) B0(0x09, events[i]);
    return count;
}
static int freeThreads(void) {
    uint32_t threads[20];
    int count = 0;
    while (count < 20) {
        threads[count] = openThread();
        if (threads[count] == NONE) break;
        count++;
    }
    for (int i = 0; i < count; i++) B0(0x0f, threads[i]);
    return count;
}

static int chainLength(int priority) {
    int count = 0;
    struct Chained * element = ((struct Chained **)CHAINS.address)[priority * 2];
    while (element && (count < 20)) {
        element = element->next;
        count++;
    }
    return count;
}

static uint32_t statusRegister(void) {
    uint32_t sr;
    __asm__ volatile("mfc0 %0, $12\n\tnop" : "=r"(sr));
    return sr;
}

static void setConf(int events, int threads, uint32_t stack) {
    enterCriticalSection();
    A0(0x9c, events, threads, stack);
}
)

CESTER_TEST(event_status_values, test_instance,
    uint32_t event = openEvent(SPEC, 0x2000, 0);
    volatile struct Evcb * block = evcb(event);
    cester_assert_uint_eq(CLASS, block->class);
    cester_assert_uint_eq(SPEC, block->spec);
    cester_assert_uint_eq(0x2000, block->mode);
    cester_assert_uint_eq(0x1000, block->status);
    B0(0x0c, event);
    cester_assert_uint_eq(0x2000, block->status);
    deliver(SPEC);
    cester_assert_uint_eq(0x4000, block->status);
    deliver(SPEC);
    cester_assert_uint_eq(0x4000, block->status);
    undeliver(SPEC);
    cester_assert_uint_eq(0x2000, block->status);
    B0(0x0d, event);
    cester_assert_uint_eq(0x1000, block->status);
    deliver(SPEC);
    undeliver(SPEC);
    cester_assert_uint_eq(0x1000, block->status);
    B0(0x09, event);
    cester_assert_uint_eq(0, block->status);
    B0(0x0c, event);
    deliver(SPEC);
    cester_assert_uint_eq(0, block->status);
    int waited = B0(0x0a, event);
    cester_assert_int_eq(0, waited);
)

// Only the low half of a handle is looked at, and nothing checks it against
// the size of the table: -1 is slot 65535.
CESTER_TEST(event_handle_is_a_bare_index, test_instance,
    uint32_t event = openEvent(SPEC, 0x2000, 0);
    int enabled = B0(0x0c, event & 0xffff);
    deliver(SPEC);
    int bare = B0(0x0b, event & 0xffff);
    deliver(SPEC);
    int junk = B0(0x0b, (event & 0xffff) | 0x12340000);
    B0(0x09, event);
    cester_assert_int_eq(1, enabled);
    cester_assert_int_eq(1, bare);
    cester_assert_int_eq(1, junk);

    volatile struct Evcb * far = evcb(NONE);
    uint32_t saved = far->status;
    far->status = 0x4000;
    int tested = B0(0x0b, NONE);
    uint32_t afterTest = far->status;
    int disabled = B0(0x0d, NONE);
    uint32_t afterDisable = far->status;
    enabled = B0(0x0c, NONE);
    uint32_t afterEnable = far->status;
    int closed = B0(0x09, NONE);
    uint32_t afterClose = far->status;
    int enabledFree = B0(0x0c, NONE);
    int disabledFree = B0(0x0d, NONE);
    int waited = B0(0x0a, NONE);
    uint32_t afterFree = far->status;
    far->status = saved;
    cester_assert_int_eq(1, tested);
    cester_assert_uint_eq(0x2000, afterTest);
    cester_assert_int_eq(1, disabled);
    cester_assert_uint_eq(0x1000, afterDisable);
    cester_assert_int_eq(1, enabled);
    cester_assert_uint_eq(0x2000, afterEnable);
    cester_assert_int_eq(1, closed);
    cester_assert_uint_eq(0, afterClose);
    cester_assert_int_eq(1, enabledFree);
    cester_assert_int_eq(1, disabledFree);
    cester_assert_int_eq(0, waited);
    cester_assert_uint_eq(0, afterFree);
)

// The mode is compared whole: 0x1000 calls back, 0x2000 marks the event, and
// any other value does neither.
// EnableEvent and DisableEvent do not check the number of the handle. OpenEvent's
// failure value reaches memory far behind the table.
CESTER_TEST(event_failed_handle_is_an_index_too, test_instance,
    volatile uint32_t * status = &evcb(NONE)->status;
    uint32_t saved = *status;
    *status = 0x1234;
    uint32_t enableReturned = B0(0x0c, NONE);
    uint32_t enabled = *status;
    uint32_t disableReturned = B0(0x0d, NONE);
    uint32_t disabled = *status;
    *status = 0;
    B0(0x0c, NONE);
    uint32_t untouched = *status;
    *status = saved;
    cester_assert_uint_eq(1, enableReturned);
    cester_assert_uint_eq(0x2000, enabled);
    cester_assert_uint_eq(1, disableReturned);
    cester_assert_uint_eq(0x1000, disabled);
    cester_assert_uint_eq(0, untouched);
)

CESTER_TEST(event_modes, test_instance,
    static const uint32_t modes[] = {0, 1, 0x1000, 0x2000, 0x3000, 0x4000, 0xffff1000};
    for (int i = 0; i < 7; i++) {
        uint32_t event = openEvent(SPEC, modes[i], callbackA);
        s_calls = 0;
        B0(0x0c, event);
        deliver(SPEC);
        int ready = B0(0x0b, event);
        evcb(event)->status = 0x4000;
        undeliver(SPEC);
        uint32_t status = evcb(event)->status;
        B0(0x09, event);
        cester_assert_int_eq(modes[i] == 0x1000 ? 1 : 0, s_calls);
        cester_assert_int_eq(modes[i] == 0x2000 ? 1 : 0, ready);
        cester_assert_uint_eq(modes[i] == 0x2000 ? 0x2000 : 0x4000, status);
    }
    uint32_t event = openEvent(SPEC, 0x1000, 0);
    B0(0x0c, event);
    deliver(SPEC);
    int ready = B0(0x0b, event);
    B0(0x09, event);
    cester_assert_int_eq(0, ready);
)

CESTER_TEST(event_callbacks_run_in_table_order, test_instance,
    uint32_t first = openEvent(SPEC, 0x1000, callbackA);
    uint32_t second = openEvent(SPEC, 0x1000, callbackB);
    s_calls = 0;
    B0(0x0c, second);
    B0(0x0c, first);
    deliver(SPEC);
    B0(0x09, first);
    B0(0x09, second);
    cester_assert_int_eq(2, s_calls);
    cester_assert_int_eq(1, s_order[0]);
    cester_assert_int_eq(2, s_order[1]);
)

// The spec is a value, not a set of bits.
CESTER_TEST(event_spec_is_compared_whole, test_instance,
    uint32_t five = openEvent(5, 0x2000, 0);
    uint32_t zero = openEvent(0, 0x2000, 0);
    B0(0x0c, five);
    B0(0x0c, zero);
    deliver(4);
    deliver(6);
    int fiveReady = B0(0x0b, five);
    int zeroReady = B0(0x0b, zero);
    deliver(0);
    int fiveAfter = B0(0x0b, five);
    int zeroAfter = B0(0x0b, zero);
    B0(0x09, five);
    B0(0x09, zero);
    cester_assert_int_eq(0, fiveReady);
    cester_assert_int_eq(0, zeroReady);
    cester_assert_int_eq(0, fiveAfter);
    cester_assert_int_eq(1, zeroAfter);
)

CESTER_TEST(event_lowest_free_slot_first, test_instance,
    uint32_t a = openEvent(SPEC, 0x2000, 0);
    uint32_t b = openEvent(SPEC, 0x2000, 0);
    uint32_t c = openEvent(SPEC, 0x2000, 0);
    B0(0x09, b);
    int slot = C0(0x04, 0);
    uint32_t again = openEvent(SPEC, 0x2000, 0);
    B0(0x09, a);
    B0(0x09, c);
    B0(0x09, again);
    cester_assert_int_eq(b & 0xffff, slot);
    cester_assert_uint_eq(b, again);
)

CESTER_TEST(thread_block, test_instance,
    int slot = C0(0x05, 0);
    uint32_t thread = openThread();
    volatile struct Tcb * block = tcb(thread);
    uint32_t status = block->status;
    int closed = B0(0x0f, thread);
    uint32_t statusClosed = block->status;
    cester_assert_int_eq(1, slot);
    cester_assert_uint_eq(0xff000001, thread);
    cester_assert_uint_eq(0x4000, status);
    cester_assert_uint_eq(0x1000, block->mode);
    cester_assert_uint_eq((uint32_t)threadEntry, block->epc);
    cester_assert_uint_eq(0x1234, block->gpr[28]);
    cester_assert_uint_eq((uint32_t)(s_stack + 240), block->gpr[29]);
    cester_assert_uint_eq((uint32_t)(s_stack + 240), block->gpr[30]);
    cester_assert_int_eq(1, closed);
    cester_assert_uint_eq(0x1000, statusClosed);
)

CESTER_TEST(thread_change, test_instance,
    uint32_t thread = openThread();
    // OpenTh leaves the status register alone.
    tcb(thread)->sr = 0x40000404;
    s_turns = 0;
    s_changeReturned = 0;
    uint32_t self = B0(0x10, 0xff000000);
    uint32_t first = B0(0x10, thread);
    int turnsFirst = s_turns;
    uint32_t second = B0(0x10, thread);
    int turnsSecond = s_turns;
    uint32_t bare = B0(0x10, thread & 0xffff);
    int turnsBare = s_turns;
    uint32_t inThread = s_changeReturned;
    uint32_t status = tcb(thread)->status;
    int closedBare = B0(0x0f, thread & 0xffff);
    uint32_t statusClosed = tcb(thread)->status;
    cester_assert_uint_eq(1, self);
    cester_assert_uint_eq(1, first);
    cester_assert_int_eq(1, turnsFirst);
    cester_assert_uint_eq(1, second);
    cester_assert_int_eq(2, turnsSecond);
    cester_assert_uint_eq(1, bare);
    cester_assert_int_eq(3, turnsBare);
    cester_assert_uint_eq(1, inThread);
    cester_assert_uint_eq(0x4000, status);
    cester_assert_int_eq(1, closedBare);
    cester_assert_uint_eq(0x1000, statusClosed);
)

CESTER_TEST(thread_lowest_free_slot_first, test_instance,
    uint32_t a = openThread();
    uint32_t b = openThread();
    B0(0x0f, a);
    int slot = C0(0x05, 0);
    uint32_t again = openThread();
    uint32_t c = openThread();
    int full = C0(0x05, 0);
    uint32_t none = openThread();
    B0(0x0f, again);
    B0(0x0f, b);
    B0(0x0f, c);
    cester_assert_int_eq(1, slot);
    cester_assert_uint_eq(a, again);
    cester_assert_int_eq(-1, full);
    cester_assert_uint_eq(NONE, none);
)

// EnterCriticalSection answers whether both enable bits were set. No other
// system call number writes the result register.
CESTER_TEST(system_calls, test_instance,
    uint32_t sr = statusRegister();
    uint32_t leave = rawSyscall(2, 0x1234);
    uint32_t enter = rawSyscall(1, 0x1234);
    uint32_t enterAgain = rawSyscall(1, 0x1234);
    uint32_t inside = statusRegister();
    uint32_t leaveAgain = rawSyscall(2, 0x5678);
    uint32_t outside = statusRegister();
    uint32_t leaveTwice = rawSyscall(2, 0x1234);
    __asm__ volatile("mtc0 %0, $12\n\tnop\n\tnop" : : "r"(outside & ~0x400));
    uint32_t enterHalf = rawSyscall(1, 0x1234);
    rawSyscall(2, 0);
    uint32_t nothing = rawSyscall(0, 0x1234);
    uint32_t unknown = rawSyscall(4, 0x1234);
    uint32_t negative = rawSyscall(NONE, 0x1234);
    if (!(sr & 1)) enterCriticalSection();
    cester_assert_uint_eq(0x1234, leave);
    cester_assert_uint_eq(1, enter);
    cester_assert_uint_eq(0, enterAgain);
    cester_assert_uint_eq(0, inside & 0x401);
    cester_assert_uint_eq(0x5678, leaveAgain);
    cester_assert_uint_eq(0x401, outside & 0x401);
    cester_assert_uint_eq(0x1234, leaveTwice);
    cester_assert_uint_eq(0, enterHalf);
    cester_assert_uint_eq(0x1234, nothing);
    cester_assert_uint_eq(0x1234, unknown);
    cester_assert_uint_eq(0x1234, negative);
)

CESTER_TEST(unknown_system_call_delivers_an_event, test_instance,
    uint32_t event = B0(0x08, 0xf0000010, 0x4000, 0x2000, 0);
    B0(0x0c, event);
    rawSyscall(0, 0);
    int zero = B0(0x0b, event);
    rawSyscall(4, 0);
    int four = B0(0x0b, event);
    B0(0x09, event);
    cester_assert_int_eq(0, zero);
    cester_assert_int_eq(1, four);
)

CESTER_TEST(handler_chains, test_instance,
    static struct Chained first;
    static struct Chained second;
    int masked = enterCriticalSection();
    int enqueued = C0(0x02, 2, &first);
    int enqueuedAgain = C0(0x02, 2, &second);
    int length = chainLength(2);
    struct Chained * next = second.next;
    uint32_t removed = C0(0x03, 2, &first);
    uint32_t removedAgain = C0(0x03, 2, &first);
    uint32_t removedLast = C0(0x03, 2, &second);
    uint32_t removedEmpty = C0(0x03, 2, &second);
    uint32_t removedElsewhere = C0(0x03, 1, &second);
    if (masked) leaveCriticalSection();
    cester_assert_int_eq(0, enqueued);
    cester_assert_int_eq(0, enqueuedAgain);
    cester_assert_int_eq(2, length);
    cester_assert_ptr_equal(&first, next);
    cester_assert_uint_eq((uint32_t)&first, removed);
    cester_assert_uint_eq(0, removedAgain);
    cester_assert_uint_eq((uint32_t)&second, removedLast);
    cester_assert_uint_eq(0, removedEmpty);
    cester_assert_uint_eq(0, removedElsewhere);
)

// The first word is the return address, the second the stack pointer.
CESTER_TEST(reset_entry_int_returns_the_default_buffer, test_instance,
    uint32_t * first = (uint32_t *)B0(0x18, 0);
    uint32_t * second = (uint32_t *)B0(0x18, 0);
    cester_assert_ptr_not_equal(NULL, first);
    cester_assert_ptr_equal(first, second);
    for (int i = 2; i < 12; i++) cester_assert_uint_eq(0, first[i]);
)

CESTER_TEST(cdrom_irq_entries_are_four_functions, test_instance,
    for (int i = 0x90; i < 0x94; i++) {
        for (int j = i + 1; j < 0x94; j++) cester_assert_uint_ne(A0TABLE[i], A0TABLE[j]);
    }
)

// The first kernel, on the SCPH-1000, has no such call and an empty entry.
CESTER_TEST(system_info, test_instance,
    if (!A0TABLE[0xb4]) return;
    static const uint32_t expected[] = {0, 0, 2048, 0, 1024, 0, 512, 0, 0, 1, 1, 1, 0, 0};
    for (int i = 0; i < 14; i++) cester_assert_uint_eq(expected[i], A0(0xb4, i + 3));
    cester_assert_uint_eq(0, A0(0xb4, NONE));
)

CESTER_TEST(kernel_memory, test_instance,
    uint32_t zero = B0(0x00, 0);
    B0(0x01, zero);
    uint32_t block = B0(0x00, 0x100);
    B0(0x01, block);
    uint32_t big = B0(0x00, 0x1000);
    B0(0x01, big);
    cester_assert_uint_ne(0, zero);
    cester_assert_uint_eq(zero, block);
    cester_assert_uint_eq(zero, big);
    cester_assert_uint_eq(0, zero & 3);
    static const uint32_t tooBig[] = {0x2000, 0x10000, 0x100000, 0x7fffffff, 0x80000000, 0xfffffff0};
    // The answer is 0 or, with a block in use, -1.
    for (int i = 0; i < 6; i++) {
        uint32_t none = B0(0x00, tooBig[i]);
        cester_assert_true((none == 0) || (none == NONE));
    }
)

// SetConf empties the kernel's memory and builds the tables again. The current
// thread goes on as thread 0, and interrupts are on when it returns.
CESTER_TEST(set_conf_resizes_the_tables, test_instance,
    static const struct { int events; int threads; uint32_t stack; } sizes[] = {
        {24, 6, 0x801fff00}, {6, 1, 0}, {64, 8, 0x12345678}, {16, 4, 0x801fff00},
    };
    for (int i = 0; i < 4; i++) {
        uint32_t events = 0;
        uint32_t threads = 0;
        uint32_t stack = 1;
        setConf(sizes[i].events, sizes[i].threads, sizes[i].stack);
        uint32_t sr = statusRegister();
        A0(0x9d, &events, &threads, &stack);
        cester_assert_uint_eq(sizes[i].events, events);
        cester_assert_uint_eq(sizes[i].threads, threads);
        cester_assert_uint_eq(sizes[i].stack, stack);
        cester_assert_uint_eq(0x401, sr & 0x401);
        cester_assert_uint_eq(sizes[i].events * 0x1c, EVENTS.size);
        cester_assert_uint_eq(sizes[i].threads * 0xc0, THREADS.size);
        cester_assert_uint_eq(THREADS.address, *(uint32_t *)PROCESSES.address);
        cester_assert_uint_eq(0x4000, tcb(0)->status);
        // Five events are the kernel's, for the CD-ROM.
        cester_assert_int_eq(sizes[i].events - 5, freeEvents());
        cester_assert_int_eq(sizes[i].threads - 1, freeThreads());
    }
)

CESTER_TEST(set_conf_opens_the_cdrom_events, test_instance,
    static const uint32_t specs[] = {0x10, 0x20, 0x40, 0x80, 0x8000};
    setConf(16, 4, 0x801fff00);
    for (int i = 0; i < 5; i++) {
        cester_assert_uint_eq(0xf0000003, evcb(i)->class);
        cester_assert_uint_eq(specs[i], evcb(i)->spec);
        cester_assert_uint_eq(0x2000, evcb(i)->mode);
        cester_assert_uint_eq(0x2000, evcb(i)->status);
    }
    uint32_t event = openEvent(SPEC, 0x2000, 0);
    B0(0x09, event);
    cester_assert_uint_eq(0xf1000005, event);
)

CESTER_TEST(set_conf_drops_what_was_open, test_instance,
    static struct Chained mine;
    uint32_t event = openEvent(SPEC, 0x2000, 0);
    openEvent(SPEC, 0x2000, 0);
    B0(0x0c, event);
    openThread();
    enterCriticalSection();
    C0(0x02, 2, &mine);
    C0(0x0a, 0, 0);
    C0(0x0a, 3, 0);
    B0(0x02, 1, 0x1234, 0);
    uint32_t mask = IMASK;
    // Of these the DMA bit stays on, so nothing may be pending there.
    IREG = 0;
    IMASK = mask | 0x79;
    A0(0x9c, 16, 4, 0x801fff00);
    uint32_t left = IMASK;
    IMASK = mask;
    cester_assert_uint_eq(0x08, left & 0x79);
    cester_assert_int_eq(11, freeEvents());
    cester_assert_int_eq(3, freeThreads());
    cester_assert_int_eq(3, chainLength(0));
    cester_assert_int_eq(4, chainLength(1));
    cester_assert_int_eq(0, chainLength(2));
    cester_assert_int_eq(1, chainLength(3));
    cester_assert_uint_eq(0, COUNTERS[1].mode & 0x3ff);
    cester_assert_uint_eq(0, COUNTERS[1].target & 0xffff);
    int timer = C0(0x0a, 0, 1);
    int vblank = C0(0x0a, 3, 1);
    cester_assert_int_eq(1, timer);
    cester_assert_int_eq(1, vblank);
)

CESTER_TEST(set_conf_frees_kernel_memory, test_instance,
    setConf(16, 4, 0x801fff00);
    uint32_t first = B0(0x00, 0x1000);
    setConf(16, 4, 0x801fff00);
    uint32_t second = B0(0x00, 0x1000);
    B0(0x01, second);
    cester_assert_uint_ne(0, first);
    cester_assert_uint_eq(first, second);
)
