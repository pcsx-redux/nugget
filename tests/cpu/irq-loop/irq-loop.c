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

#include "common/hardware/counters.h"
#include "common/hardware/hwregs.h"
#include "common/syscalls/syscalls.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

// Interrupts that come while a loop of two pieces runs. The first piece clears
// a flag, the second one sets it. A timer interrupt can come anywhere in such
// a loop, so its handler has to find both values. An emulator that looks for
// interrupts at only one place of the loop always finds the same one. Lucky
// Luke (Europe) has an idle thread like this, and its main thread waits for the
// flag in an interrupt.

#define SAMPLES 1000

CESTER_BODY(
    void loopBranchThenJump(volatile uint32_t * flag);
    void loopTwoJumps(volatile uint32_t * flag);
    extern uint32_t loopExit[];
    void installExceptionHandlers(uint32_t (*handler)(uint32_t * regs, uint32_t from));
    void uninstallExceptionHandlers();

    static volatile uint32_t s_flag;
    static volatile uint32_t s_irqs;
    static volatile uint32_t s_other;
    static volatile uint32_t s_set;

    static uint32_t handler(uint32_t * regs, uint32_t from) {
        uint32_t cause, epc;
        asm volatile("mfc0 %0, $13\nnop\nmfc0 %1, $14\nnop" : "=r"(cause), "=r"(epc));
        if ((cause & 0x7c) != 0) {
            s_other++;
            return epc + 4;
        }
        // acknowledge timer 2 (IRQ6) and clear its flags
        IREG = ~(1u << 6);
        (void)COUNTERS[2].mode;
        s_irqs++;
        s_set += s_flag;
        // Longer than the handler takes, and a different one each time: with a
        // fixed target the interrupts could keep coming at one place of the loop.
        COUNTERS[2].target = 1000 + s_irqs % 13;
        return s_irqs < SAMPLES ? epc : (uint32_t)loopExit;
    }

    static uint32_t getSR() {
        uint32_t sr;
        asm volatile("mfc0 %0, $12\nnop" : "=r"(sr));
        return sr;
    }
    static void setSR(uint32_t sr) { asm volatile("mtc0 %0, $12\nnop\nnop" : : "r"(sr)); }

    static void sample(const char * name, void (*loop)(volatile uint32_t *)) {
        uint32_t oldSR = getSR();
        setSR(oldSR & ~1u);
        uint32_t oldIMASK = IMASK;
        s_irqs = s_other = s_set = 0;
        s_flag = 0;
        installExceptionHandlers(handler);
        syscall_flushCache();
        COUNTERS[2].mode = 0;
        COUNTERS[2].value = 0;
        COUNTERS[2].target = 1000;
        IMASK = 1u << 6;
        IREG = 0;
        COUNTERS[2].mode = TM_RESET_TARGET | TM_IRQ_TARGET | TM_IRQ_REPEAT;
        setSR((oldSR & ~0x1fu) | 0x401u);
        loop(&s_flag);
        setSR(getSR() & ~1u);
        COUNTERS[2].mode = 0;
        IMASK = 0;
        IREG = 0;
        uninstallExceptionHandlers();
        syscall_flushCache();
        IMASK = oldIMASK;
        setSR(oldSR);
        ramsyscall_printf("IRQLOOP: OBS %s irqs=%d other=%d set=%d clear=%d\n", name, s_irqs, s_other, s_set, s_irqs - s_set);
    }
)

#define CHECK(loop) \
    sample(#loop, loop); \
    cester_assert_uint_eq(0, s_other); \
    cester_assert_uint_eq(SAMPLES, s_irqs); \
    cester_assert_uint_gt(s_set, 0); \
    cester_assert_uint_lt(s_set, SAMPLES);

CESTER_TEST(branch_then_jump, irq_loop_tests,
    CHECK(loopBranchThenJump)
)

CESTER_TEST(two_jumps, irq_loop_tests,
    CHECK(loopTwoJumps)
)
