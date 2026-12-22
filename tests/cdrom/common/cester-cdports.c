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

// This file isn't to be compiled directly. Polled access to the CD-ROM ports
// with the interrupt masked, for tests that look at the ports themselves and
// need no disc.

// clang-format off

CESTER_BODY(
    #define CDP_BASE 0xbf801800
    #define CDP_REG(n) (*(volatile uint8_t *)(CDP_BASE + (n)))
    #define CDP_T2_VALUE (*(volatile uint16_t *)0xbf801120)
    #define CDP_T2_MODE (*(volatile uint16_t *)0xbf801124)
    #define CDP_IMASK (*(volatile uint32_t *)0xbf801074)
    #define CDP_IREG (*(volatile uint32_t *)0xbf801070)

    static int s_cdpInterruptsWereEnabled;
    static uint32_t s_cdpIMask;
    static uint16_t s_cdpT2Mode;
    static uint8_t s_cdpBank;
    static uint8_t s_cdpMask;
    static uint8_t s_cdpResp[16];
    static int s_cdpRespSize;

    static void cdpBank(int bank) { CDP_REG(0) = bank; }

    static void cdpDelay(int ms) {
        while (ms--) {
            uint16_t start = CDP_T2_VALUE;
            while ((uint16_t)(CDP_T2_VALUE - start) < 4234);
        }
    }

    // Returns the pending cause, or 0 when none came. Leaves bank 1 selected.
    static int cdpWaitCause(int ms) {
        cdpBank(1);
        while (ms--) {
            if (CDP_REG(3) & 7) {
                // The bits do not always change together, so read again.
                cdpDelay(1);
                return CDP_REG(3) & 7;
            }
            cdpDelay(1);
        }
        return 0;
    }

    // Clears the cause and the parameter FIFO. Of two writes to HCLRCTL right
    // behind each other the second can be lost, so there is a wait in between.
    static void cdpAck(void) {
        cdpBank(1);
        CDP_REG(3) = 0x1f;
        cdpDelay(1);
        CDP_REG(3) = 0x40;
        cdpDelay(1);
    }

    static int cdpFinish(void) {
        int cause = cdpWaitCause(2000);
        s_cdpRespSize = 0;
        while ((CDP_REG(0) & 0x20) && (s_cdpRespSize < 16)) s_cdpResp[s_cdpRespSize++] = CDP_REG(1);
        cdpAck();
        return cause;
    }

    static int cdpCommand(uint8_t command, const uint8_t* params, int count) {
        cdpBank(0);
        for (int i = 0; i < count; i++) CDP_REG(2) = params[i];
        CDP_REG(1) = command;
        return cdpFinish();
    }

    // The drive answers GetStat with an acknowledge and one status byte.
    static int cdpAnswers(void) { return (cdpCommand(1, 0, 0) == 3) && (s_cdpRespSize == 1); }

    static void cdpBegin(void) {
        s_cdpInterruptsWereEnabled = enterCriticalSection();
        s_cdpIMask = CDP_IMASK;
        CDP_IMASK = 0;
        s_cdpT2Mode = CDP_T2_MODE;
        CDP_T2_MODE = 0x200;
        s_cdpBank = CDP_REG(0) & 3;
        cdpBank(0);
        s_cdpMask = CDP_REG(3) & 0x1f;
        cdpAck();
        // The first status after a power-on or a lid event can carry old flags.
        cdpAnswers();
    }

    static void cdpEnd(void) {
        cdpAck();
        cdpBank(1);
        CDP_REG(2) = s_cdpMask;
        cdpBank(s_cdpBank);
        CDP_T2_MODE = s_cdpT2Mode;
        CDP_IREG = ~4;
        CDP_IMASK = s_cdpIMask & 0x7ff;
        if (s_cdpInterruptsWereEnabled) leaveCriticalSection();
    }
)
