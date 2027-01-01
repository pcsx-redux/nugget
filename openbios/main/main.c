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

#include "openbios/main/main.h"

#include <stdint.h>

#include "common/hardware/cop0.h"
#include "common/hardware/dma.h"
#include "common/hardware/hwregs.h"
#include "common/hardware/spu.h"
#include "common/kernel/openbios.h"
#include "common/psxlibc/ctype.h"
#include "common/psxlibc/handlers.h"
#include "common/psxlibc/setjmp.h"
#include "common/psxlibc/string.h"
#include "common/syscalls/syscalls.h"
#include "monitor/monitor.h"
#include "monitor/transport.h"
#include "openbios/cdrom/cdrom.h"
#include "openbios/fileio/fileio.h"
#include "openbios/kernel/events.h"
#include "openbios/kernel/globals.h"
#include "openbios/kernel/handlers.h"
#include "openbios/kernel/libcmisc.h"
#include "openbios/kernel/psxexe.h"
#include "openbios/kernel/setjmp.h"
#include "openbios/kernel/threads.h"
#include "openbios/kernel/util.h"
#include "openbios/main/splash.h"
#include "openbios/pio/pio.h"
#include "openbios/shell/shell.h"
#include "openbios/tty/tty.h"

static void boot(char *systemCnfPath, char *binaryPath, int warm);

static void bootFromDisc(int warm) {
#ifdef OPENBIOS_BOOT_MODE_NO_CDROM
    boot(NULL, NULL, warm);
#else
    char binaryPath[80];
    char systemCnfPath[80];

    strcpy(systemCnfPath, "cdrom:");
    strcat(systemCnfPath, "SYSTEM.CNF;1");
    strcpy(binaryPath, "cdrom:");
    strcat(binaryPath, "PSX.EXE;1");
    boot(systemCnfPath, binaryPath, warm);
#endif
}

void bootThunk() { bootFromDisc(0); }

static __attribute__((noreturn, used)) void warmBootMain() {
    bootFromDisc(1);
    __builtin_unreachable();
}

// A0:A0. Restarts the kernel and starts the same file again, without the shell
// and without reading SYSTEM.CNF: the table sizes are those of the last SetConf.
// Called by programs that want to start over, from any stack; the kernel goes
// back to its own, out of the way of what it is about to load.
void warmBoot() {
    enterCriticalSection();
    __asm__ volatile(
        "la   $sp, __sp\n"
        "move $fp, $sp\n"
        "la   $t0, %0\n"
        "jr   $t0\n"
        "nop\n"
        :
        : "i"(warmBootMain));
    __builtin_unreachable();
}

#ifdef OPENBIOS_INSTALL_TTY_CONSOLE
#define DEFAULT_TTY_INSTALL 1
#else
#define DEFAULT_TTY_INSTALL 0
#endif

#ifdef OPENBIOS_MONITOR
void installSio1Tty(void);
#endif

int main() {
    // __globals60.ramsize would be set here in the retail BIOS, however we have
    // already done so in the startup code (it's easier to do it there for
    // arcade boards - the ZN kernel does the same).
    __globals60.unk1 = 0x00;
    __globals60.unk2 = 0xff;

    POST = 0x0f;
    muteSpu();

    // Pre- and post-boot hooks are implemented in the retail BIOS through two
    // separate functions for each hook, one in charge of validating the
    // signature and the other actually jumping to the vector. For simplicity's
    // sake, both steps are combined into a call to a single function here. The
    // 573 and ZN kernels lack these calls completely (rather than stubbing out
    // the function's body as done here).
    runExp1PreHook();
    POST = 0x0e;

    // Same as above, the retail BIOS lacks the drawSplashScreen() call
    // completely instead of merely stubbing out the function. Note that this
    // functionality is in no way arcade-specific, so it makes sense to allow
    // enabling it regardless of the target platform.
    drawSplashScreen();
    g_installTTY = DEFAULT_TTY_INSTALL;
    bootThunk();
}

struct Configuration {
    int taskCount, eventsCount;
    void *stackBase;
};

// getConfiguration(), in assembly, is the only reader of some of it.
static __attribute__((used)) struct Configuration s_configuration;
extern const struct Configuration g_defaultConfiguration;

static void initHandlersArray(int priorities) {
    unsigned size = priorities * sizeof(struct HandlersStorage);
    struct HandlersStorage *ptr = syscall_kmalloc(size);
    if (!ptr || (ptr == (struct HandlersStorage *)-1)) return;
    psxbzero(ptr, size);
    __globals.handlersArray = ptr;
    __globals.handlersArraySize = size;
}

struct JmpBuf g_ioAbortJmpBuf;

// There's a sort of a flaw here. The exception syscall can be overriden,
// and there's sections of the cdrom code that expects it to be able to
// return. Therefore, syscall_exception isn't flagged as noreturn, but
// this one is, because the code in boot() and Main() aren't expecting it
// to return at all. At the end of the day, I think the cdrom code is
// being too defensive in how this behaves, and syscall_exception ought
// to be flagged noreturn.
static __attribute__((noreturn)) void fatal(int code) {
    POST = 0x0f;
    syscall_exception(0x42, code);
    __builtin_unreachable();
}

#define SETJMPFATAL(code)                             \
    {                                                 \
        if (psxsetjmp(&g_ioAbortJmpBuf)) fatal(code); \
    }

#ifndef OPENBIOS_BOOT_MODE_NO_CDROM
static char s_binaryPath[128];
#define MAX_BINARY_PATH (sizeof(s_binaryPath) - 1)

// The SYSTEM.CNF parser in the retail BIOS is hopelessly and
// irrevocably buggy. These bugs will not be reproduced here,
// because doing this sort of bugs on purpose would be, in fact
// a really difficult thing to do. So this parser is going to be
// a SYSTEM.CNF parser, but not the exact one from the retail bios.
// Specifically, the BOOT line parser will try to parse a command
// line argument. There are multiple ways this can happen on a
// retail bios, but this parser will chose to separate it using
// the tabulation character ('\t', or character 9) or a space.
// Last but not least, the retail bios will screw things up
// fairly badly if the file isn't terminated using CRLFs.
static void findWordItem(const char *systemCnf, void *item_, const char *name) {
    uint32_t *item = (uint32_t *)item_;
    char c;
    const unsigned size = strlen(name);
    while (strncmp(systemCnf, name, size) != 0) {
        while ((c = *systemCnf++)) {
            if (c == '\n') break;
            if (c == '\r') break;
        }
        if (!c) return;
    }

    systemCnf += size;
    while ((c = *systemCnf++)) {
        if (c == '=') break;
        if (!isspace(c)) return;
    }
    if (!c) return;

    uint32_t value = 0;
    int started = 0;
    while (1) {
        c = *systemCnf++;
        if (((c == '\r') || (c == '\n')) && !started) return;
        if (isspace(c) && !started) continue;
        // Without a digit there is no number, and the default stays.
        if (!isxdigit(c) && !started) return;
        started = 1;
        if (isxdigit(c)) {
            value <<= 4;
            if (isdigit(c)) {
                value |= c - '0';
            } else {
                c = tolower(c);
                value |= c - 'a' + 10;
            }
        } else {
            // Anything else ends the number, as in the retail kernels: Namco
            // Tennis Smash Court (Europe) has "EVENT = 10H".
            *item = value;
            psxprintf("%s\t%08x\n", name, value);
            return;
        }
    }
}

static void findStringItem(const char *systemCnf, char *const binaryPath, char *const cmdLine, const char *const name) {
    char c;
    const unsigned size = strlen(name);
    while (strncmp(systemCnf, name, size) != 0) {
        while ((c = *systemCnf++)) {
            if (c == '\n') break;
            if (c == '\r') break;
        }
        if (!c) return;
    }

    systemCnf += size;
    while ((c = *systemCnf++)) {
        if (c == '=') break;
        if (!isspace(c)) return;
    }
    if (!c) return;

    int parseArg = 0;
    char *binPtr = binaryPath;
    int started = 0;
    while (1) {
        c = *systemCnf++;
        if (isspace(c) && !started) continue;
        started = 1;
        if ((parseArg = (c == '\t') || (c == ' '))) break;
        if ((c == '\r') || (c == '\n') || (c == 0)) break;
        // Too long to be kept. Half a path is another file's, so there is no path
        // then, which fails like a file that is not there. The retail kernel
        // writes over its tables' sizes and crashes.
        if ((binPtr - binaryPath) == MAX_BINARY_PATH) {
            binPtr = binaryPath;
            break;
        }
        *binPtr++ = c;
    }
    *binPtr = 0;

    char *cmdPtr = cmdLine;
    while (parseArg) {
        c = *systemCnf++;
        if ((c == '\r') || (c == '\n') || (c == 0)) break;
        if ((cmdPtr - cmdLine) >= 0x7f) break;
        *cmdPtr++ = c;
    }
    *cmdPtr = 0;

    psxprintf("BOOT =\t%s\n", binaryPath);
    psxprintf("argument =\t%s\n", cmdLine);
}

static void loadSystemCnf(const char *systemCnf, struct Configuration *configuration, char *binaryPath) {
    // The retail kernels start from 0 for all three. Without events they then
    // wait for the drive forever, and without threads the registers get saved
    // to memory that is still free.
    configuration->eventsCount = g_defaultConfiguration.eventsCount;
    configuration->taskCount = g_defaultConfiguration.taskCount;
    // 0 leaves the stack where the kernel has it.
    configuration->stackBase = NULL;
    *binaryPath = 0;
    char *cmdLine = (char *)0x180;

    *cmdLine = 0;
    findWordItem(systemCnf, &configuration->taskCount, "TCB");
    findWordItem(systemCnf, &configuration->eventsCount, "EVENT");
    findWordItem(systemCnf, &configuration->stackBase, "STACK");
    findStringItem(systemCnf, binaryPath, cmdLine, "BOOT");
}
#endif

// The memory the retail kernel uses for this, so that its tables end up at the
// same addresses. Nothing is linked there: see kseg0 in psx-bios.ld.
#define HEAP_SIZE 0x2000
#define HEAP_BASE ((void *)0xa000e000)

// Returns 0 if the tables did not fit.
static int kernelSetup() {
    psxprintf("KERNEL SETUP!\n");
    syscall_kernInitheap(HEAP_BASE, HEAP_SIZE);

    initHandlersArray(4);
    syscall_enqueueSyscallHandler(0);
    syscall_enqueueIrqHandler(3);
    if (!initEvents(s_configuration.eventsCount) && s_configuration.eventsCount) return 0;
    if (!initThreads(1, s_configuration.taskCount)) return 0;
    syscall_enqueueRCntIrqs(1);
    initializeCDRomHandlersAndEvents();
    return 1;
}

void *__attribute__((long_call)) fastMemset(void *ptr, int value, size_t num);

static void zeroUserMemoryUntilStack() {
    uintptr_t stackPtr;
    __asm__ volatile("move %0, $sp" : "=r"(stackPtr));

    uintptr_t end = stackPtr & 0x3fffffff;
    fastMemset((void *)0xa0010000, 0, end - 0x10000);
}

// The retail shell exits with its reverb preset running and every voice
// routed into it, unmuted, CD input enabled at zero volume. Hand the game
// the same register file. The shell's sound never played here, so the
// reverb work area is cleared first, by DMA from user memory that
// zeroUserMemoryUntilStack() has just cleared.
static void handOffSpu() {
    static const uint16_t s_reverb[32] = {
        0x033d, 0x0231, 0x7e00, 0x5000, 0xb400, 0xb000, 0x4c00, 0xb000, 0x6000, 0x5400, 0x1ed6,
        0x1a31, 0x1d14, 0x183b, 0x1bc2, 0x16b2, 0x1a32, 0x15ef, 0x15ee, 0x1055, 0x1334, 0x0f2d,
        0x11f6, 0x0c5d, 0x1056, 0x0ae1, 0x0ae0, 0x07a2, 0x0464, 0x0232, 0x8000, 0x8000,
    };
    const uint32_t base = 0xe128 << 3;

    SPU_CTRL = 0x8000;
    SPU_RAM_DTC = 4;
    SPU_RAM_DTA = 0xe128;
    SPU_CTRL = 0x8020;
    while ((SPU_STATUS & 0x30) != 0x20);
    uint32_t dpcr = DPCR;
    DPCR = dpcr | 0x00080000;
    DMA_CTRL[DMA_SPU].MADR = 0x00010000;
    DMA_CTRL[DMA_SPU].BCR = (((0x80000 - base) / 64) << 16) | 0x10;
    DMA_CTRL[DMA_SPU].CHCR = 0x01000201;
    while (DMA_CTRL[DMA_SPU].CHCR & 0x01000000);
    // The SPU drains its FIFO after the DMA reports done; give it at least
    // 128 samples before stopping the transfer.
    for (volatile unsigned i = 0; i < 0x10000; i++);
    DPCR = dpcr;
    SPU_CTRL = 0x8000;

    volatile uint16_t *reverb = (volatile uint16_t *)SPU_REVERB;
    for (unsigned i = 0; i < 32; i++) reverb[i] = s_reverb[i];
    SPU_REVERB_ADDR = 0xe128;
    SPU_REVERB_EN_LOW = 0xffff;
    SPU_REVERB_EN_HIGH = 0x00ff;
    SPU_VOL_CD_LEFT = 0;
    SPU_VOL_CD_RIGHT = 0;
    SPU_REVERB_LEFT = 0x5ebc;
    SPU_REVERB_RIGHT = 0x5ebc;
    SPU_VOL_MAIN_LEFT = 0x3fff;
    SPU_VOL_MAIN_RIGHT = 0x37ef;
    SPU_CTRL = 0xc085;
}

#define s_binaryInfo (*(struct psxExeHeader *)&g_readBuffer[READ_BUFFER_SIZE])

// This is another horror. The location of this variable is technically
// 0xa000dffc, which is the upper part of the kernel memory section.
// It is however unset by the kernel itself, and written to directly
// by the shell. It'll be written to 1 by the shell before returning
// to the bios code. We'll just let it be set to 0, thus making
// the cdrom never being reset in the gameMainThunk function.
static int s_needsCDRomReset = 0;

void gameMainThunk(struct psxExeHeader *binaryInfo, int argc, char **argv) {
    leaveCriticalSection();
    if (s_needsCDRomReset) {
        if (cdromReadTOC() < 0) syscall_exception(0x44, 0x38b);
        if (cdromReset() < 0) syscall_exception(0x44, 0x38b);
    }
    enterCriticalSection();
    // Fixing SaGa Frontier (USA) when in fastboot mode, as it relies
    // on the side effect of the shell running to enable the display.
    GPU_STATUS = 0x03000000;
    // The retail shell leaves its logo's GTE projection in place: screen
    // offset 320.0 x 240.0, H = 1024, ZSF3 = 0x155, ZSF4 = 0x100. Hand
    // the game the same control registers.
    __asm__ volatile(
        "ctc2 %0, $24\n"
        "ctc2 %1, $25\n"
        "ctc2 %2, $26\n"
        "ctc2 %3, $29\n"
        "ctc2 %4, $30\n"
        :
        : "r"(0x01400000), "r"(0x00f00000), "r"(0x400), "r"(0x155), "r"(0x100));
    bootExec(binaryInfo, argc, argv);
}

extern struct BuildId __build_id, __build_id_end;

// This function is specific to the ZN kernel and prints some basic information
// about the amount of memory installed on the board, complete with typos and a
// hint at the fact there may have been a version of the SPU with support for
// more than 512 KB of RAM.
static void printBoardConfiguration() {
#if defined(OPENBIOS_BOARD_ZN1) || defined(OPENBIOS_BOARD_ZN2)
    uint8_t config = ZN_BOARD_CONFIG;
    int is2MBSPURAM = (config >> 2) & 1;
    int is2MBVRAM = (config >> 3) & 1;
    int revision = (config >> 5) & 7;
    psxprintf("Borad Configuration: %02x (rev=%d,mem=%dM,smem=%cM,vmem=%dM)\n", config, revision - 2,
              __globals60.ramsize, is2MBSPURAM ? '2' : 'h', is2MBVRAM + 1);
#endif
}

#ifndef OPENBIOS_BOOT_MODE_NO_CDROM
// Sets s_configuration and s_binaryPath from SYSTEM.CNF, or to the defaults.
static void loadConfiguration(const char *systemCnfPath, const char *binaryPath) {
    SETJMPFATAL(0x386);
    POST = 9;
    SETJMPFATAL(0x387);
    int fd = syscall_open(systemCnfPath, PSXF_READ);
    if (fd < 0) {
        SETJMPFATAL(0x391);
        *((uint32_t *)0x00000180) = 0;
        s_configuration = g_defaultConfiguration;
        strcpy(s_binaryPath, binaryPath);
    } else {
        psxprintf("setup file    : %s\n", systemCnfPath);
        SETJMPFATAL(0x38f);
        int sysCnfSize = syscall_read(fd, g_readBuffer, READ_BUFFER_SIZE);
        // An empty file is an error to read. As in the retail kernel, it names no
        // file to boot, and PSX.EXE does not take its place.
        if (sysCnfSize < 0) sysCnfSize = 0;
        // A word that the end of the buffer may have cut in half is left out.
        if ((sysCnfSize == READ_BUFFER_SIZE) && (getFileFromHandle(fd)->length > READ_BUFFER_SIZE)) {
            do sysCnfSize--;
            while (sysCnfSize && g_readBuffer[sysCnfSize] && !isspace(g_readBuffer[sysCnfSize]));
        }
        g_readBuffer[sysCnfSize] = 0;
        syscall_close(fd);
        SETJMPFATAL(0x390);
        loadSystemCnf(g_readBuffer, &s_configuration, s_binaryPath);
    }
}
#endif

static void boot(char *systemCnfPath, char *binaryPath, int warm) {
    POST = 1;
    writeCOP0Status(readCOP0Status() & ~0x401);
    muteSpu();
    clearZNRegisters();
    POST = 2;
    // The 573 kernel kicks the watchdog before, after and in the middle of
    // copyDataAndInitializeBSS(), as it is by far the slowest part of the
    // initialization sequence.
    clearWatchdog();
    // A warm boot keeps these two, which are about to be cleared.
    struct Configuration configuration = s_configuration;
#ifndef OPENBIOS_BOOT_MODE_NO_CDROM
    char previousBinaryPath[sizeof(s_binaryPath)];
    if (warm) {
        strcpy(previousBinaryPath, s_binaryPath);
        binaryPath = previousBinaryPath;
    }
#endif
    copyDataAndInitializeBSS();
    POST = 3;
    clearWatchdog();
    copyA0table();
    installKernelHandlers();
    syscall_patchA0table();
    // Even though we install the exception handler here, it won't be
    // working properly until we reach the initThreads call later.
    // If any exception or interrupt happens between these two calls,
    // things will go haywire very quickly.
    syscall_installExceptionHandler();
    syscall_setDefaultExceptionJmpBuf();
    POST = 4;
    muteSpu();
    IMASK = 0;
    IREG = 0;
    syscall_setupFileIO(g_installTTY);
    POST = 5;
    /* this is a bit specific to OpenBIOS to retrieve the buildid from the raw data */
    {
        char buildIDstring[65] = "unknown";
        if (&__build_id != &__build_id_end) {
            uint32_t count = __build_id.descsz;
            if (count > 32) count = 32;
            const uint8_t *buildId = __build_id.strings + __build_id.namesz;
            static const char *const hex = "0123456789abcdef";
            for (int i = 0; i < count; i++) {
                uint8_t c = buildId[i];
                buildIDstring[i * 2 + 0] = hex[(c >> 4) & 0xf];
                buildIDstring[i * 2 + 1] = hex[c & 0xf];
            }
            buildIDstring[count * 2] = 0;
        }
        psxprintf("PS-X Realtime Kernel OpenBios - build id %s.\nCopyright (C) 2019-2027 PCSX-Redux authors.\n",
                  buildIDstring);
    }
    printBoardConfiguration();
    POST = 6;
    muteSpu();
    s_configuration = warm ? configuration : g_defaultConfiguration;
    psxprintf("KERNEL SETUP!\n");
    syscall_kernInitheap(HEAP_BASE, HEAP_SIZE);
    initHandlersArray(4);
    syscall_enqueueSyscallHandler(0);
    syscall_enqueueIrqHandler(3);
    initEvents(s_configuration.eventsCount);
    initThreads(1, s_configuration.taskCount);
    syscall_enqueueRCntIrqs(1);
    muteSpu();
    SETJMPFATAL(0x385);
    POST = 7;
    // There's an obvious mistake here in the code.
    // startShell is called without an argument from this function,
    // but startShell is taking care of saving $a0 and passing it
    // down to the shell when calling it.
    // As a result, in the retail bios, the static value that's
    // always passed down to the shell is 0x07, due to the POST
    // set just above, and the way this is deterministic.
#ifdef OPENBIOS_H2X00_MONITOR
    // H2x00 resident debug monitor. The kernel is fully initialized at this
    // point (heap, handlers array, syscall/IRQ handlers, events, threads, RCnt
    // IRQs, and the exception handler are all installed), which is exactly the
    // state the monitor needs in order to own the exception path. We skip the
    // interactive shell and the CD/game boot entirely; monitorMain() brings up
    // the ATCONS word-channel transport, announces HELLO, and runs the command
    // loop. It never returns, which will cull the rest of the boot sequence
    // (including the shell and game boot) from being compiled.
    monitorMain();
#elif defined(OPENBIOS_MONITOR)
    // The same monitor on a byte link (SIO1, FT232H). The kernel tty moves
    // onto that link first, so the target's console text reaches the host.
    transportInit();
    installSio1Tty();
    monitorMain();
#endif
    if (!warm) startShell(7);

#ifndef OPENBIOS_BOOT_MODE_NO_CDROM
    POST = 8;
    IMASK = 0;
    IREG = 0;
    initCDRom();
    SETJMPFATAL(0x399);
    // See the note about hooks in main().
    // As on the retail kernels: not on a warm boot.
    if (!warm) runExp1PostHook();
    psxprintf("\nBOOTSTRAP LOADER\n");
    if (warm) {
        strcpy(s_binaryPath, binaryPath);
    } else {
        loadConfiguration(systemCnfPath, binaryPath);
        SETJMPFATAL(0x388);
        kernelSetup();
    }
    psxprintf("boot file     : %s\n", s_binaryPath);
    SETJMPFATAL(0x389);
    zeroUserMemoryUntilStack();
    if (!warm) handOffSpu();
    if (!loadExe(s_binaryPath, &s_binaryInfo)) fatal(0x38a);
    psxprintf("EXEC:PC0(%08x)  T_ADDR(%08x)  T_SIZE(%08x)\n", s_binaryInfo.pc, s_binaryInfo.text_addr,
              s_binaryInfo.text_size);
    psxprintf("boot address  : %08x %08x\nExecute !\n\n", s_binaryInfo.pc, s_configuration.stackBase);
    s_binaryInfo.stack_start = (uintptr_t)s_configuration.stackBase;
    s_binaryInfo.stack_size = 0;
    // the original format string says S_SIZE(%08), which is obviously wrong...
    psxprintf("                S_ADDR(%08x)  S_SIZE(%08x)\n", s_configuration.stackBase, 0);
    enterCriticalSection();
    SETJMPFATAL(0x38b);
    gameMainThunk((struct psxExeHeader *)((uintptr_t)&s_binaryInfo | 0xa0000000), 1, NULL);
#endif

    psxprintf("End of Main\n");
    fatal(0x38c);
}

// Rebuilds the kernel's tables with the new sizes. Everything allocated from
// the kernel's memory is gone: events, threads other than the caller, which
// becomes thread 0, and handlers. The stack pointer is only recorded.
// Tables that do not fit in the kernel's memory leave the sizes as they were,
// where the retail kernel crashes.
void setConfiguration(int eventsCount, int taskCount, void *stackBase) {
    if ((eventsCount < 0) || (eventsCount > HEAP_SIZE) || (taskCount < 1) || (taskCount > HEAP_SIZE)) return;
    struct Configuration previous = s_configuration;
    s_configuration.taskCount = taskCount;
    s_configuration.eventsCount = eventsCount;
    s_configuration.stackBase = stackBase;
    // The exception handler saves the registers in the memory that is being
    // handed out again. initializeCDRomHandlersAndEvents(), the last step,
    // turns interrupts back on, whatever they were on entry.
    enterCriticalSection();
    if (kernelSetup()) return;
    s_configuration = previous;
    kernelSetup();
}

// void getConfiguration(int *eventsCount, int *taskCount, void **stackBase);
// Some games find s_configuration in the operands of the first two
// instructions here, and write to it themselves: Spec Ops: Airborne Commando
// does. They expect the address of stackBase there, and the other two values
// in the two words before it, as in the retail kernels.
__asm__(
    "    .pushsection .text.getConfiguration, \"ax\", @progbits\n"
    "    .set push\n"
    "    .set noreorder\n"
    "    .align 2\n"
    "    .global getConfiguration\n"
    "    .type getConfiguration, @function\n"
    "getConfiguration:\n"
    "    lui   $t6, %hi(s_configuration + 8)\n"
    "    lw    $t6, %lo(s_configuration + 8)($t6)\n"
    "    lui   $t7, %hi(s_configuration)\n"
    "    sw    $t6, 0($a2)\n"
    "    addiu $t7, %lo(s_configuration)\n"
    "    lw    $t6, 4($t7)\n"
    "    lw    $t7, 0($t7)\n"
    "    sw    $t6, 0($a0)\n"
    "    jr    $ra\n"
    "    sw    $t7, 0($a1)\n"
    "    .size getConfiguration, . - getConfiguration\n"
    "    .set pop\n"
    "    .popsection\n");
