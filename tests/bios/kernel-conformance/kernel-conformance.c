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

// What the B0 and C0 kernel calls return and do, as the retail kernel answers.
// The same program runs on a console, on a retail image and on OpenBIOS, and
// has to pass on all three. Needs no disc and no memory card.

// clang-format off

CESTER_BODY(
uint32_t bioscall(uint32_t table, uint32_t index, ...);

static volatile int s_calls;
static void callback(void) { s_calls++; }

static const uint32_t CLASS = 0xf4000001;
static const uint32_t SPEC = 4;

static void deliver(void) { B0(0x07, CLASS, SPEC); }
static int test(uint32_t event) { return B0(0x0b, event); }

static uint32_t openEnabled(void) {
    uint32_t event = B0(0x08, CLASS, SPEC, 0x2000, 0);
    B0(0x0c, event);
    return event;
}

static uint32_t timerMode(int timer, uint32_t flags) {
    if (B0(0x02, timer, 0x1234, flags) != 1) return 0xffffffff;
    return COUNTERS[timer].mode & 0x1ff;
}

// The error a call left behind, clearing nothing: call it right after.
static int lastError(void) { return B0(0x54, 0); }

static char s_buffer[128];
static uint32_t s_stack[64];
static void threadEntry(void) { while (1); }
static uint32_t marker(void) { return 0x1234567; }
#define LOW ((volatile uint32_t *)0x80000000)
)

CESTER_TEST(event_is_silent_until_enabled, test_instance,
    uint32_t event = B0(0x08, CLASS, SPEC, 0x2000, 0);
    cester_assert_uint_eq(0xf100, event >> 16);
    deliver();
    cester_assert_int_eq(0, test(event));
    cester_assert_int_eq(0, B0(0x0a, event));
    cester_assert_int_eq(1, B0(0x0c, event));
    cester_assert_int_eq(0, test(event));
    deliver();
    int first = test(event);
    int second = test(event);
    cester_assert_int_eq(1, first);
    cester_assert_int_eq(0, second);
    B0(0x09, event);
)

CESTER_TEST(event_only_matches_its_class_and_spec, test_instance,
    uint32_t event = openEnabled();
    B0(0x07, CLASS, SPEC + 1);
    B0(0x07, CLASS + 1, SPEC);
    cester_assert_int_eq(0, test(event));
    B0(0x09, event);
)

CESTER_TEST(event_undeliver_and_wait, test_instance,
    uint32_t event = openEnabled();
    deliver();
    B0(0x20, CLASS, SPEC);
    int undelivered = test(event);
    cester_assert_int_eq(0, undelivered);
    deliver();
    int waited = B0(0x0a, event);
    int left = test(event);
    cester_assert_int_eq(1, waited);
    cester_assert_int_eq(0, left);
    B0(0x09, event);
)

CESTER_TEST(event_enable_and_disable_drop_a_delivery, test_instance,
    uint32_t event = openEnabled();
    deliver();
    B0(0x0c, event);
    int afterEnable = test(event);
    deliver();
    B0(0x0d, event);
    B0(0x0c, event);
    int afterDisable = test(event);
    cester_assert_int_eq(0, afterEnable);
    cester_assert_int_eq(0, afterDisable);
    B0(0x09, event);
)

CESTER_TEST(event_callback, test_instance,
    uint32_t event = B0(0x08, CLASS, SPEC, 0x1000, callback);
    s_calls = 0;
    deliver();
    cester_assert_int_eq(0, s_calls);
    B0(0x0c, event);
    deliver();
    deliver();
    cester_assert_int_eq(2, s_calls);
    cester_assert_int_eq(0, test(event));
    B0(0x09, event);
)

CESTER_TEST(event_closed_handle, test_instance,
    uint32_t event = openEnabled();
    cester_assert_int_eq(1, B0(0x09, event));
    cester_assert_int_eq(1, B0(0x09, event));
    cester_assert_int_eq(0, test(event));
    cester_assert_int_eq(1, B0(0x0c, event));
    cester_assert_int_eq(1, B0(0x0d, event));
    uint32_t again = openEnabled();
    cester_assert_uint_eq(event, again);
    B0(0x09, again);
)

CESTER_TEST(event_table_full, test_instance,
    uint32_t events[40];
    int count = 0;
    while (count < 40) {
        events[count] = B0(0x08, CLASS, SPEC, 0x2000, 0);
        if (events[count] == 0xffffffff) break;
        count++;
    }
    cester_assert_int_lt(count, 40);
    while (count--) B0(0x09, events[count]);
)

CESTER_TEST(thread_table, test_instance,
    uint32_t threads[8];
    int count = 0;
    while (count < 8) {
        threads[count] = B0(0x0e, threadEntry, s_stack + 60, 0);
        if (threads[count] == 0xffffffff) break;
        cester_assert_uint_eq(0xff000001 + count, threads[count]);
        count++;
    }
    cester_assert_int_lt(count, 8);
    for (int i = 0; i < count; i++) cester_assert_int_eq(1, B0(0x0f, threads[i]));
    cester_assert_int_eq(1, B0(0x0f, threads[0]));
)

// Flag bit 0 picks the system clock; without it, bit 8 of the mode is set and
// the counter runs off the pixel clock or the horizontal blanks.
CESTER_TEST(init_timer_modes, test_instance,
    for (int timer = 0; timer < 3; timer++) {
        cester_assert_uint_eq(0x148, timerMode(timer, 0x0000));
        cester_assert_uint_eq(0x048, timerMode(timer, 0x0001));
        cester_assert_uint_eq(0x149, timerMode(timer, 0x0010));
        cester_assert_uint_eq(0x049, timerMode(timer, 0x0011));
        cester_assert_uint_eq(0x158, timerMode(timer, 0x1000));
        cester_assert_uint_eq(0x059, timerMode(timer, 0x1011));
        cester_assert_uint_eq(0x148, timerMode(timer, 0x2000));
        cester_assert_uint_eq(0x1234, COUNTERS[timer].target & 0xffff);
    }
    cester_assert_int_eq(0, B0(0x02, 3, 0x1234, 0));
)

// Every timer call looks at the low half of the number only.
CESTER_TEST(timer_numbers_are_sixteen_bits, test_instance,
    int started = B0(0x02, 0x10001, 0x51234, 1);
    uint32_t target = COUNTERS[1].target & 0xffff;
    COUNTERS[1].value = 0x100;
    int value = B0(0x03, 0x10001);
    int restarted = B0(0x06, 0x10001);
    int past = B0(0x03, 0x10003);
    cester_assert_int_eq(1, started);
    cester_assert_uint_eq(0x1234, target);
    cester_assert_int_ne(0, value);
    cester_assert_int_eq(1, restarted);
    cester_assert_int_eq(0, past);
)

CESTER_TEST(timer_irqs, test_instance,
    uint32_t saved = IMASK;
    for (int timer = 0; timer < 3; timer++) {
        int enabled = B0(0x04, timer);
        uint32_t on = IMASK;
        int disabled = B0(0x05, timer);
        uint32_t off = IMASK;
        IMASK = saved;
        cester_assert_int_eq(1, enabled);
        cester_assert_int_eq(1, disabled);
        cester_assert_uint_eq(0x10 << timer, on & (0x10 << timer));
        cester_assert_uint_eq(0, off & (0x10 << timer));
        cester_assert_int_eq(1, B0(0x06, timer));
    }
    int enabled = B0(0x04, 3);
    IMASK = saved;
    cester_assert_int_eq(0, enabled);
    cester_assert_int_eq(0, B0(0x06, 3));
    cester_assert_int_eq(0, B0(0x03, 3));
)

CESTER_TEST(auto_ack_flags_return_the_old_one, test_instance,
    for (int timer = 0; timer < 4; timer++) {
        int old = C0(0x0a, timer, 0);
        int zero = C0(0x0a, timer, 1);
        int one = C0(0x0a, timer, old);
        cester_assert_int_eq(0, zero);
        cester_assert_int_eq(1, one);
    }
    int old = B0(0x5b, 0);
    int zero = B0(0x5b, 5);
    int five = B0(0x5b, old);
    cester_assert_int_eq(0, zero);
    cester_assert_int_eq(5, five);
)

CESTER_TEST(errors_no_such_device, test_instance,
    cester_assert_int_eq(-1, B0(0x32, "zz:foo", 1));
    cester_assert_int_eq(19, lastError());
    cester_assert_int_eq(-1, B0(0x36, 9));
    cester_assert_int_eq(9, lastError());
    cester_assert_int_eq(0, B0(0x40, "zz:X"));
    cester_assert_int_eq(19, lastError());
    B0(0x36, 9);
    cester_assert_int_eq(0, B0(0x41, "zz:"));
    cester_assert_int_eq(19, lastError());
    B0(0x36, 9);
    cester_assert_int_eq(0, B0(0x44, "zz:A", "zz:B"));
    cester_assert_int_eq(19, lastError());
    B0(0x36, 9);
    cester_assert_int_eq(0, B0(0x45, "zz:A"));
    cester_assert_int_eq(19, lastError());
    B0(0x36, 9);
    cester_assert_int_eq(0, B0(0x46, "zz:A"));
    cester_assert_int_eq(19, lastError());
    B0(0x36, 9);
    cester_assert_int_eq(0, B0(0x42, "zz:*", s_buffer));
    cester_assert_int_eq(19, lastError());
    B0(0x36, 9);
    cester_assert_int_eq(0, B0(0x59, "zz:"));
    cester_assert_int_eq(19, lastError());
)

CESTER_TEST(errors_bad_handle, test_instance,
    cester_assert_int_eq(-1, B0(0x33, 9, 0, 0));
    cester_assert_int_eq(9, lastError());
    cester_assert_int_eq(-1, B0(0x34, 9, s_buffer, 4));
    cester_assert_int_eq(-1, B0(0x35, 9, s_buffer, 4));
    cester_assert_int_eq(-1, B0(0x36, 99));
    cester_assert_int_eq(-1, B0(0x37, 9, 0, 0));
    cester_assert_int_eq(9, lastError());
    B0(0x32, "zz:foo", 1);
    cester_assert_int_eq(19, lastError());
    cester_assert_int_eq(-1, B0(0x55, 9));
    cester_assert_int_eq(9, lastError());
)

CESTER_TEST(path_calls_without_media, test_instance,
    cester_assert_int_eq(1, B0(0x59, "cdrom:"));
    cester_assert_int_eq(0, B0(0x59, "bu00:"));
    cester_assert_int_eq(0, B0(0x40, "bu00:X"));
    cester_assert_int_eq(1, B0(0x46, "cdrom:X"));
    cester_assert_int_eq(1, B0(0x45, "cdrom:X"));
    cester_assert_int_eq(1, B0(0x41, "cdrom:"));
    cester_assert_int_eq(0, B0(0x44, "bu00:A", "cdrom:B"));
    cester_assert_int_eq(18, lastError());
    cester_assert_int_eq(1, B0(0x44, "cdrom:A", "cdrom1:B"));
)

CESTER_TEST(krom, test_instance,
    uint32_t first = B0(0x51, 0x8140);
    uint32_t second = B0(0x51, 0x889f);
    cester_assert_uint_eq(first + 0x1e, B0(0x51, 0x8141));
    cester_assert_uint_eq(first + 0x3f * 0x1e, B0(0x51, 0x8180));
    cester_assert_uint_eq(first + 0x3d4a, B0(0x51, 0x84be));
    cester_assert_uint_eq(first + 0x3d68, second);
    cester_assert_uint_eq(second + 0xb94 * 0x1e, B0(0x51, 0x9872));
    cester_assert_uint_eq(0xffffffff, B0(0x51, 0x84bf));
    cester_assert_uint_eq(0xffffffff, B0(0x51, 0x889e));
    cester_assert_uint_eq(0xffffffff, B0(0x51, 0x9873));
    cester_assert_uint_eq(0xffffffff, B0(0x51, 0x0041));
)

CESTER_TEST(entries_without_a_function, test_instance,
    for (int i = 0x0e; i < 0x12; i++) cester_assert_uint_eq(0, C0(i, 1));
    cester_assert_uint_eq(0, C0(0x14, 1));
)

CESTER_TEST(card_find_mode, test_instance,
    C0(0x1a, 1);
    cester_assert_int_eq(1, C0(0x1d, 0));
    C0(0x1a, 0);
    cester_assert_int_eq(0, C0(0x1d, 0));
)

// Address 0 holds a copy of the exception vector, which is what a program that
// follows a NULL pointer reads. InstallExceptionHandlers writes both.
CESTER_TEST(exception_vector_is_also_at_zero, test_instance,
    uint32_t saved[4];
    uint32_t written[4];
    for (int i = 0; i < 4; i++) {
        saved[i] = LOW[i];
        LOW[i] = 0x5a5a5a5a;
    }
    C0(0x07, 0);
    for (int i = 0; i < 4; i++) {
        written[i] = LOW[i];
        LOW[i] = saved[i];
    }
    // The first word is lost to the CD-ROM code, see the next case.
    for (int i = 1; i < 4; i++) cester_assert_uint_eq(LOW[32 + i], saved[i]);
    for (int i = 0; i < 4; i++) cester_assert_uint_eq(LOW[32 + i], written[i]);
)

// What games find there through a null pointer: the address of the exception
// handler in the vector's second word, and a null pointer at 0x140c. The first
// kernel, on the SCPH-1000, has no A(B4h), its handler is at 0xc50, and it has
// something else at 0x140c.
CESTER_TEST(low_ram_through_null_pointers, test_instance,
    if (!LOW[0x200 / 4 + 0xb4]) {
        cester_assert_uint_eq(0x275a0c50, LOW[1]);
        return;
    }
    cester_assert_uint_eq(0x275a0c80, LOW[1]);
    cester_assert_uint_eq(0, LOW[0x140c / 4]);
)

// The kernel's CD-ROM interrupt code counts from 0 to 3 in the word at
// address 0 when it has acknowledged one.
CESTER_TEST(cd_interrupt_writes_to_zero, test_instance,
    uint32_t mask = IMASK;
    enterCriticalSection();
    uint32_t saved = LOW[0];
    A0(0xa2, 0);
    int autoAck = A0(0x9e, 0, 1);
    CDROM_REG0 = 1;
    CDROM_REG3 = 0x1f;
    CDROM_REG2 = 0x1f;
    IREG = ~IRQ_CDROM;
    IMASK = IRQ_CDROM;
    LOW[0] = 0x5a5a5a5a;
    CDROM_REG0 = 0;
    CDROM_REG1 = CDL_NOP;
    leaveCriticalSection();
    for (volatile int i = 0; (i < 1000000) && (LOW[0] == 0x5a5a5a5a); i++);
    enterCriticalSection();
    uint32_t written = LOW[0];
    LOW[0] = saved;
    IMASK = mask;
    A0(0x9e, 0, autoAck);
    A0(0xa3, 0);
    leaveCriticalSection();
    cester_assert_uint_eq(3, written);
)

// GetC0Table and GetB0Table give any caller the tables the calls go through.
CESTER_TEST(tables_can_be_changed, test_instance,
    volatile uint32_t * c0 = (volatile uint32_t *)B0(0x56, 0);
    volatile uint32_t * b0 = (volatile uint32_t *)B0(0x57, 0);
    uint32_t savedB = b0[0x54];
    uint32_t savedC = c0[0x0e];
    b0[0x54] = (uint32_t)marker;
    c0[0x0e] = (uint32_t)marker;
    uint32_t fromB = B0(0x54, 0);
    uint32_t fromC = C0(0x0e, 0);
    b0[0x54] = savedB;
    c0[0x0e] = savedC;
    cester_assert_uint_eq(0x1234567, fromB);
    cester_assert_uint_eq(0x1234567, fromC);
    cester_assert_uint_eq(0, C0(0x0e, 0));
)
