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

// The retail kernel's objects and the calls that manage them: the table of
// tables at 100h, devices and file handles, events, threads, the interrupt
// chains, the timer calls, the critical section syscalls and SetConf.
//
// There are two retail kernels: the first one, as in the SCPH-1000, and the one
// that ROMs have since version 2.1. GetSystemInfo tells them apart. Every case
// prints what it read and puts the kernel back as it found it, up to set_conf:
// SetConf rebuilds the chains, the events and the threads. Timer modes and
// targets, and the ChangeClearRCnt flags, are not put back.

#include <stdint.h>

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

// OpenBIOS has its own ROM header, and its B0 and C0 tables are at other
// addresses.
#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#include "kernel-objects.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

// First, so that it sees memory as the program was handed it. Word 0 starts as
// a copy of the vector too, see cd_init_overwrites_address_0. What the BIOS
// shell or a loader left behind (events, interrupt masks) is only printed.
CESTER_TEST(state_at_start, test_instance,
    copyWords(s_zeroAtStart, (void *)0x80000000, 16);
    LOG("KOBJ start\n");
    LOG("  word 0: %08x %08x %08x %08x\n", s_zeroAtStart[0], s_zeroAtStart[1], s_zeroAtStart[2], s_zeroAtStart[3]);
    LOG("  word 80h: %08x %08x %08x %08x\n", HW_U32(0x80000080), HW_U32(0x80000084), HW_U32(0x80000088), HW_U32(0x8000008c));
    LOG("  A(B4h) entry: %08x\n", A0_TABLE[0xb4]);
    LOG("  version: %s\n", hasGetSystemInfo() ? (const char *)K(getSystemInfo)(2) : (const char *)0xbfc00129);
    LOG("  ROM date: %08x, GUI string: %s\n", HW_U32(0xbfc00100), (const char *)0xbfc7ff32);
    uint32_t patched = 0;
    for (uint32_t i = 0; i < 0x6500; i += 4) {
        uint32_t ram = HW_U32(0xa0000500 + i);
        uint32_t rom = HW_U32(0xbfc10000 + i);
        if (ram != rom && patched++ < 12) LOG("  kernel word %08x: RAM %08x ROM %08x\n", 0x500 + i, ram, rom);
    }
    LOG("  kernel words that differ from the ROM: %d\n", patched);
    LOG("  SR=%08x I_MASK=%03x I_STAT=%03x\n", getSR(), getMask(), IREG & 0x7ff);
    dumpEvents();
    dumpChains("start");
    for (uint32_t i = 0; i < TCB_COUNT; i++) {
        LOG("  TCB %d: status=%04x word4=%08x SR=%08x epc=%08x\n", i, TCBS[i].flags, TCBS[i].flags2, TCBS[i].registers.SR, TCBS[i].registers.returnPC);
    }
    uint32_t first = hasGetSystemInfo() ? 0x275a0c80 : 0x275a0c50;
    cester_assert_uint_eq(first, s_zeroAtStart[1]);
    cester_assert_uint_eq(0x03400008, s_zeroAtStart[2]);
    cester_assert_uint_eq(0, s_zeroAtStart[3]);
)

// All but the SCPH-1000 have "System ROM Version" there, and the letter of the
// region 32 bytes on. Striker Pro 2000 (USA) looks for the S. This Is Football
// (Europe) needs a letter.
CESTER_TEST(rom_version_text, test_instance,
    static const char expected[] = "System ROM Version ";
    const volatile char *text = (const volatile char *)0xbfc7ff32;
    if (hasGetSystemInfo()) {
        for (unsigned i = 0; i < sizeof(expected) - 1; i++) cester_assert_int_eq(expected[i], text[i]);
        char region = text[32];
        LOG("KOBJ region %02x\n", region);
        cester_assert_int_eq(1, (region == 'A') || (region == 'E') || (region == 'J'));
    }
)

CESTER_TEST(table_of_tables, test_instance,
    uint32_t ev = 0;
    uint32_t th = 0;
    uint32_t stack = 0;
    K(getConf)(&ev, &th, &stack);
    LOG("KOBJ GetConf events=%x threads=%x stack=%08x\n", ev, th, stack);
    struct KernelTable t[T_COUNT];
    copyWords(t, TABLES, sizeof(t));
    for (int i = 0; i < T_COUNT; i++) LOG("  [%03x] base=%08x size=%x\n", 0x100 + i * 8, t[i].base, t[i].size);
    LOG("  current TCB=%08x\n", CURRENT_TCB);
    cester_assert_uint_eq(4 * 8, t[T_EXCB].size);
    cester_assert_uint_eq(4, t[T_PCB].size);
    cester_assert_uint_eq(4 * 0xc0, t[T_TCB].size);
    cester_assert_uint_eq(16 * 0x1c, t[T_EVCB].size);
    cester_assert_uint_eq(16 * 0x2c, t[T_FCB].size);
    cester_assert_uint_eq(10 * 0x50, t[T_DCB].size);
    uint32_t running = CURRENT_TCB->flags;
    cester_assert_uint_eq(0x4000, running);
)

CESTER_TEST(devices, test_instance,
    LOG("KOBJ devices\n");
    for (uint32_t i = 0; i < DCB_COUNT; i++) {
        volatile struct DCB *d = &DCBS[i];
        if (!d->name) continue;
        LOG("  DCB %d \"%s\" flags=%x block=%x \"%s\"\n", i, (const char *)d->name, d->flags, d->blockSize, (const char *)d->longName);
        for (int j = 0; j < 16; j += 4) LOG("    %02x: %08x %08x %08x %08x\n", 0x10 + j * 4, d->calls[j], d->calls[j + 1], d->calls[j + 2], d->calls[j + 3]);
    }
    for (int i = 0; i < 16; i++) {
        volatile struct FCB *f = &FCBS[i];
        LOG("  FCB %d status=%x port=%x pos=%x flags=%x error=%x device=%08x size=%x number=%x\n", i, f->status, f->port, f->position, f->flags, f->error, f->device, f->size, f->number);
    }
    volatile struct DCB *cd = findDevice("cdrom");
    volatile struct DCB *bu = findDevice("bu");
    // The tty may be a loader's own, so the kernel's silent one is added again,
    // in the first free slot, and taken out by hand.
    uint32_t slot = 0;
    while (slot < DCB_COUNT && DCBS[slot].name) slot++;
    int added = syscall_addDummyConsoleDevice();
    volatile struct DCB *tty = &DCBS[slot];
    cester_assert_ptr_not_equal((void *)cd, 0);
    cester_assert_ptr_not_equal((void *)bu, 0);
    struct DCB c;
    struct DCB b;
    struct DCB t;
    copyWords(&c, cd, sizeof(c));
    copyWords(&b, bu, sizeof(b));
    copyWords(&t, tty, sizeof(t));
    int isTty = streq((const char *)t.name, "tty");
    tty->name = 0;
    LOG("  added DCB %d returns %d: \"%s\" flags=%x block=%x \"%s\"\n", slot, added, isTty ? "tty" : "?", t.flags, t.blockSize, (const char *)t.longName);
    cester_assert_int_eq(1, isTty);
    cester_assert_uint_eq(0x14, c.flags);
    cester_assert_uint_eq(0x800, c.blockSize);
    cester_assert_int_eq(1, streq((const char *)c.longName, "CD-ROM"));
    cester_assert_uint_eq(0x14, b.flags);
    cester_assert_uint_eq(0x80, b.blockSize);
    cester_assert_int_eq(1, streq((const char *)b.longName, "MEMORY CARD"));
    cester_assert_uint_eq(1, t.flags);
    cester_assert_uint_eq(1, t.blockSize);
    cester_assert_int_eq(1, streq((const char *)t.longName, "CONSOLE"));
)

// open() fills the handle from the device; the handle number is the index of
// the block, and close() only clears its status.
CESTER_TEST(open_and_close_fill_the_fcb, test_instance,
    volatile struct DCB *tty = findDevice("tty");
    int expected = freeHandle();
    int fd = syscall_open("tty00:", 0x1235);
    struct FCB f;
    copyWords(&f, &FCBS[fd & 15], sizeof(f));
    int closed = syscall_close(fd);
    uint32_t after = FCBS[fd & 15].status;
    int again = syscall_close(fd);
    int port2 = syscall_open("tty2:", 1);
    uint32_t p2 = FCBS[port2 & 15].port;
    if (port2 >= 0) syscall_close(port2);
    int zero = syscall_open("tty:", 0);
    uint32_t z = FCBS[zero & 15].status;
    if (zero >= 0) {
        FCBS[zero & 15].status = 0;
    }
    int next = freeHandle();
    LOG("KOBJ open fd=%d status=%x port=%x flags=%x pos=%x number=%x device=%08x, close=%d status=%x, again=%d\n", fd, f.status, f.port, f.flags, f.position, f.number, f.device, closed, after, again);
    LOG("  tty2: fd=%d port=%x; mode 0: fd=%d status=%x, free handle now %d\n", port2, p2, zero, z, next);
    cester_assert_int_eq(expected, fd);
    cester_assert_uint_eq(0x1235, f.status);
    cester_assert_uint_eq(0, f.port);
    cester_assert_uint_eq(tty->flags, f.flags);
    cester_assert_uint_eq(0, f.position);
    cester_assert_uint_eq((uint32_t)fd, f.number);
    cester_assert_uint_eq((uint32_t)tty, f.device);
    cester_assert_int_eq(fd, closed);
    cester_assert_uint_eq(0, after);
    cester_assert_int_eq(-1, again);
    cester_assert_uint_eq(2, p2);
    // Mode 0 returns a handle whose block still counts as free.
    cester_assert_int_eq(expected, zero);
    cester_assert_uint_eq(0, z);
    cester_assert_int_eq(expected, next);
)

// Handles 0 and 1 are the console, which leaves 14. The 15th open does not
// return: the kernel goes through _ioabort, so longjmp(ioabortbuffer, 1).
// With that call hooked to return, open gives -1 and error 18h.
CESTER_TEST(open_handles_run_out, test_instance,
    int fds[17];
    int n = 0;
    uint32_t slot = hasGetSystemInfo() ? 0xb2 : 0x14;
    uint32_t saved = A0_TABLE[slot];
    s_realLongjmp = A0_TABLE[0x14];
    int firstFree = freeHandle();
    int freeCount = 0;
    for (int i = 0; i < 16; i++) freeCount += FCBS[i].status == 0;
    while (n < 16 && freeHandle() >= 0) {
        fds[n] = syscall_open("tty00:", 1);
        if (fds[n] < 0) break;
        n++;
    }
    LOG("KOBJ handles: %d free from %d, %d opened, now one more\n", freeCount, firstFree, n);
    s_abortCalls = 0;
    s_abortParam = 0;
    s_abortReturns = 0;
    A0_TABLE[slot] = (uint32_t)(slot == 0x14 ? (void *)longjmpHook : (void *)abortRawHook);
    volatile int returned = 0;
    if (syscall_setjmp(&s_abortBuf) == 0) {
        syscall_open("tty00:", 1);
        returned = 1;
    }
    uint32_t calls = s_abortCalls;
    uint32_t param = s_abortParam;
    primeErrno();
    s_abortReturns = 1;
    int extra = syscall_open("tty00:", 1);
    int openErr = K(getErrno)();
    primeErrno();
    int erased = K(erase)("tty00:x");
    int eraseErr = K(getErrno)();
    A0_TABLE[slot] = saved;
    for (int i = 0; i < n; i++) syscall_close(fds[i]);
    LOG("  returned=%d aborts=%d param=%d; hooked: open=%d errno=%x erase=%d errno=%x\n", returned, calls, param, extra, openErr, erased, eraseErr);
    cester_assert_int_eq(14, n);
    cester_assert_int_eq(2, firstFree);
    cester_assert_int_eq(0, returned);
    cester_assert_uint_eq(1, calls);
    cester_assert_uint_eq(1, param);
    cester_assert_int_eq(-1, extra);
    cester_assert_int_eq(0x18, openErr);
    cester_assert_int_eq(0, erased);
    cester_assert_int_eq(0x18, eraseErr);
)

// isatty gives 1 for a device with flag bit 1, and does not look at whether
// the handle is open.
CESTER_TEST(isatty_reads_device_flag, test_instance,
    static struct DCB duart;
    int fd = freeHandle();
    struct FCB saved;
    copyWords(&saved, &FCBS[fd], sizeof(saved));
    copyWords(&duart, findDevice("tty"), sizeof(duart));
    int r0 = K(isatty)(0);
    int r1 = K(isatty)(1);
    forgeFile(fd, findDevice("cdrom"), 0, 0);
    int cd = K(isatty)(fd);
    forgeFile(fd, findDevice("bu"), 0, 0);
    int bu = K(isatty)(fd);
    duart.flags = 3;
    forgeFile(fd, &duart, 0, 0);
    int serial = K(isatty)(fd);
    FCBS[fd].status = 0;
    int closed = K(isatty)(fd);
    duart.flags = 1;
    int dummy = K(isatty)(fd);
    int bad = K(isatty)(16);
    int neg = K(isatty)(-1);
    copyWords(&FCBS[fd], &saved, sizeof(saved));
    LOG("KOBJ isatty 0:%d 1:%d cdrom:%d bu:%d flags3:%d closed:%d flags1:%d 16:%d -1:%d\n", r0, r1, cd, bu, serial, closed, dummy, bad, neg);
    int console = (findDevice("tty")->flags >> 1) & 1;
    cester_assert_int_eq(console, r0);
    cester_assert_int_eq(console, r1);
    cester_assert_int_eq(0, cd);
    cester_assert_int_eq(0, bu);
    cester_assert_int_eq(1, serial);
    cester_assert_int_eq(1, closed);
    cester_assert_int_eq(0, dummy);
    cester_assert_int_eq(0, bad);
    cester_assert_int_eq(0, neg);
)

// The error word is set to another value before every call, so each of these
// had to be written by the call itself.
CESTER_TEST(errno_bad_handle, test_instance,
    char buf[4];
    int r[7];
    int e[7];
    int bad = freeHandle();
    LOG("KOBJ errno, closed handle %d\n", bad);
    #define PRIME13 syscall_open("nodevice:", 1)
    PRIME13; r[0] = syscall_close(bad); e[0] = K(getErrno)();
    PRIME13; r[1] = K(lseek)(bad, 0, 0); e[1] = K(getErrno)();
    PRIME13; r[2] = syscall_read(bad, buf, 1); e[2] = K(getErrno)();
    PRIME13; r[3] = syscall_write(bad, buf, 1); e[3] = K(getErrno)();
    PRIME13; r[4] = K(ioctl)(bad, 0, 0); e[4] = K(getErrno)();
    PRIME13; r[5] = K(getError)(bad); e[5] = K(getErrno)();
    PRIME13; r[6] = syscall_close(16); e[6] = K(getErrno)();
    int good = K(getError)(0);
    PRIME13; int pos = K(lseek)(0, 0, 1); int kept = K(getErrno)();
    for (int i = 0; i < 7; i++) LOG("  call %d: %d errno=%x\n", i, r[i], e[i]);
    LOG("  getError(0)=%x; lseek(0,0,1)=%d leaves errno=%x\n", good, pos, kept);
    for (int i = 0; i < 7; i++) {
        cester_assert_int_eq(-1, r[i]);
        cester_assert_int_eq(9, e[i]);
    }
    cester_assert_int_eq(0x13, kept);
)

CESTER_TEST(errno_unknown_device, test_instance,
    int r[7];
    int e[7];
    LOG("KOBJ errno, unknown device\n");
    primeErrno(); r[0] = syscall_open("nodevice:x", 1); e[0] = K(getErrno)();
    primeErrno(); r[1] = K(cd)("nodevice:x"); e[1] = K(getErrno)();
    primeErrno(); r[2] = K(testDevice)("nodevice:x"); e[2] = K(getErrno)();
    primeErrno(); r[3] = K(erase)("nodevice:x"); e[3] = K(getErrno)();
    primeErrno(); r[4] = K(undelete)("nodevice:x"); e[4] = K(getErrno)();
    primeErrno(); r[5] = K(format)("nodevice:"); e[5] = K(getErrno)();
    primeErrno(); r[6] = K(rename)("nodevice:x", "nodevice:y"); e[6] = K(getErrno)();
    int leftOver = freeHandle();
    primeErrno(); int td = K(testDevice)("cdrom:"); int tdErr = K(getErrno)();
    primeErrno(); int upper = syscall_open("TTY:", 1); int upperErr = K(getErrno)();
    if (upper >= 0) syscall_close(upper);
    primeErrno(); int across = K(rename)("bu00:x", "cdrom:x"); int acrossErr = K(getErrno)();
    primeErrno(); int unknown2 = K(rename)("bu00:x", "nodevice:x"); int unknown2Err = K(getErrno)();
    for (int i = 0; i < 7; i++) LOG("  call %d: %d errno=%x\n", i, r[i], e[i]);
    LOG("  testdevice(cdrom:)=%d errno=%x; TTY: %d errno=%x\n", td, tdErr, upper, upperErr);
    LOG("  rename bu to cdrom: %d errno=%x, bu to unknown: %d errno=%x, first free handle %d\n", across, acrossErr, unknown2, unknown2Err, leftOver);
    cester_assert_int_eq(-1, r[0]);
    cester_assert_int_eq(0x13, e[0]);
    for (int i = 1; i < 7; i++) {
        cester_assert_int_eq(0, r[i]);
        cester_assert_int_eq(0x13, e[i]);
    }
    cester_assert_int_eq(2, leftOver);
    cester_assert_int_eq(1, td);
    cester_assert_int_eq(9, tdErr);
    cester_assert_int_eq(-1, upper);
    cester_assert_int_eq(0x13, upperErr);
    cester_assert_int_eq(0, across);
    cester_assert_int_eq(0x12, acrossErr);
    cester_assert_int_eq(0, unknown2);
    cester_assert_int_eq(0x12, unknown2Err);
)

CESTER_TEST(errno_position_and_alignment, test_instance,
    static uint8_t buf[0x800];
    int fd = freeHandle();
    struct FCB saved;
    copyWords(&saved, &FCBS[fd], sizeof(saved));
    LOG("KOBJ errno, positions\n");
    volatile struct DCB *cd = findDevice("cdrom");
    volatile struct DCB *bu = findDevice("bu");
    int r[5];
    int e[5];
    int g[5];
    primeErrno(); forgeFile(fd, cd, 1, 0x1000); r[0] = syscall_read(fd, buf, 0x800); e[0] = K(getErrno)(); g[0] = K(getError)(fd);
    primeErrno(); forgeFile(fd, cd, 0, 0x1000); r[1] = syscall_read(fd, buf, 0x80); e[1] = K(getErrno)(); g[1] = K(getError)(fd);
    primeErrno(); forgeFile(fd, cd, 0x1000, 0x1000); r[2] = syscall_read(fd, buf, 0x800); e[2] = K(getErrno)(); g[2] = K(getError)(fd);
    primeErrno(); forgeFile(fd, bu, 1, 0x2000); r[3] = syscall_read(fd, buf, 0x80); e[3] = K(getErrno)(); g[3] = K(getError)(fd);
    primeErrno(); forgeFile(fd, bu, 0x2000, 0x2000); r[4] = syscall_read(fd, buf, 0x80); e[4] = K(getErrno)(); g[4] = K(getError)(fd);
    forgeFile(fd, bu, 0x100, 0x2000);
    int set = K(lseek)(fd, 0x40, 0);
    int fwd = K(lseek)(fd, 0x40, 1);
    int back = K(lseek)(fd, -0x100, 1);
    int past = K(lseek)(fd, 0x9000, 0);
    primeErrno(); int end = K(lseek)(fd, 0x10, 2); int endErr = K(getErrno)();
    primeErrno(); int three = K(lseek)(fd, 0, 3); int threeErr = K(getErrno)();
    int threeFd = K(getError)(fd);
    copyWords(&FCBS[fd], &saved, sizeof(saved));
    for (int i = 0; i < 5; i++) LOG("  read %d: %d errno=%x getError=%x\n", i, r[i], e[i], g[i]);
    LOG("  lseek set=%x fwd=%x back=%x past=%x end=%x errno=%x type3=%x errno=%x getError=%x\n", set, fwd, back, past, end, endErr, three, threeErr, threeFd);
    for (int i = 0; i < 5; i++) {
        cester_assert_int_eq(-1, r[i]);
        cester_assert_int_eq(0x16, e[i]);
        cester_assert_int_eq(0x16, g[i]);
    }
    cester_assert_int_eq(0x40, set);
    cester_assert_int_eq(0x80, fwd);
    cester_assert_int_eq(-0x80, back);
    cester_assert_int_eq(0x9000, past);
    // Type 2 moves nothing and reports nothing.
    cester_assert_int_eq(0x9000, end);
    cester_assert_int_eq(9, endErr);
    cester_assert_int_eq(-1, three);
    cester_assert_int_eq(0x16, threeErr);
    cester_assert_int_eq(0x16, threeFd);
)

CESTER_TEST(open_event_fills_the_evcb, test_instance,
    uint32_t slot = 0;
    while (slot < EVCB_COUNT && EVCBS[slot].status) slot++;
    struct EvCB saved;
    struct EvCB e;
    copyWords(&saved, &EVCBS[slot], sizeof(saved));
    for (int i = 0; i < 7; i++) {
        if (i != 1) ((volatile uint32_t *)&EVCBS[slot])[i] = 0xa5000000 + i;
    }
    uint32_t h = syscall_openEvent(0xf3000001, 0x0123, 0x2000, eventCallback);
    copyWords(&e, &EVCBS[slot], sizeof(e));
    int c = syscall_closeEvent(h);
    uint32_t closed = evStatus(h);
    uint32_t classKept = EVCBS[slot].class_;
    copyWords(&EVCBS[slot], &saved, sizeof(saved));
    LOG("KOBJ OpenEvent=%08x slot=%d class=%08x status=%x spec=%x mode=%x func=%08x unused=%08x %08x close=%d status=%x class=%08x\n", h, slot, e.class_, e.status, e.spec, e.mode, e.func, e.unused[0], e.unused[1], c, closed, classKept);
    cester_assert_uint_eq(0xf1000000 | slot, h);
    cester_assert_uint_eq(0xf3000001, e.class_);
    cester_assert_uint_eq(0x1000, e.status);
    cester_assert_uint_eq(0x0123, e.spec);
    cester_assert_uint_eq(0x2000, e.mode);
    cester_assert_uint_eq((uint32_t)eventCallback, e.func);
    cester_assert_uint_eq(0xa5000005, e.unused[0]);
    cester_assert_uint_eq(0xa5000006, e.unused[1]);
    cester_assert_int_eq(1, c);
    cester_assert_uint_eq(0, closed);
    cester_assert_uint_eq(0xf3000001, classKept);
)

CESTER_TEST(open_event_until_full, test_instance,
    static uint32_t h[64];
    uint32_t expected = freeEvents();
    uint32_t n = 0;
    while (n < 64) {
        h[n] = syscall_openEvent(0xf3000002, 1, 0x2000, 0);
        if (h[n] == 0xffffffff) break;
        n++;
    }
    uint32_t last = h[n];
    // The lowest free block is the one handed out.
    syscall_closeEvent(h[1]);
    uint32_t reused = syscall_openEvent(0xf3000002, 1, 0x2000, 0);
    uint32_t second = h[1];
    for (uint32_t i = 0; i < n; i++) syscall_closeEvent(h[i]);
    uint32_t left = freeEvents();
    LOG("KOBJ OpenEvent %d free of %d, %d opened, then %08x, reuse %08x after closing %08x\n", expected, EVCB_COUNT, n, last, reused, second);
    cester_assert_uint_eq(expected, n);
    cester_assert_uint_eq(0xffffffff, last);
    cester_assert_uint_eq(second, reused);
    cester_assert_uint_eq(expected, left);
)

CESTER_TEST(event_mode_2000h, test_instance,
    s_callbacks = 0;
    uint32_t h = syscall_openEvent(0xf3000003, 0x10, 0x2000, eventCallback);
    uint32_t st[10];
    int r[10];
    syscall_deliverEvent(0xf3000003, 0x10); st[0] = evStatus(h);
    r[0] = syscall_testEvent(h);
    r[1] = K(waitEvent)(h);
    r[2] = syscall_enableEvent(h); st[1] = evStatus(h);
    r[3] = syscall_testEvent(h);
    // Class and spec both have to match; a spec is not a bit mask.
    syscall_deliverEvent(0xf3000003, 0x30); st[2] = evStatus(h);
    syscall_deliverEvent(0xf3000004, 0x10); st[3] = evStatus(h);
    syscall_deliverEvent(0xf3000003, 0x10); st[4] = evStatus(h);
    r[4] = syscall_testEvent(h); st[5] = evStatus(h);
    r[5] = syscall_testEvent(h);
    syscall_deliverEvent(0xf3000003, 0x10);
    r[6] = K(waitEvent)(h); st[6] = evStatus(h);
    syscall_deliverEvent(0xf3000003, 0x10);
    syscall_undeliverEvent(0xf3000003, 0x30); st[7] = evStatus(h);
    syscall_undeliverEvent(0xf3000003, 0x10); st[8] = evStatus(h);
    syscall_deliverEvent(0xf3000003, 0x10);
    r[7] = K(disableEvent)(h); st[9] = evStatus(h);
    r[8] = syscall_testEvent(h);
    syscall_enableEvent(h);
    syscall_deliverEvent(0xf3000003, 0x10);
    r[9] = syscall_enableEvent(h); uint32_t reenabled = evStatus(h);
    syscall_closeEvent(h);
    uint32_t cb = s_callbacks;
    LOG("KOBJ mode 2000h status"); for (int i = 0; i < 10; i++) LOG(" %x", st[i]);
    LOG("; returns"); for (int i = 0; i < 10; i++) LOG(" %d", r[i]);
    LOG("; callbacks=%d enable on ready=%x\n", cb, reenabled);
    static const uint32_t wantSt[10] = {0x1000, 0x2000, 0x2000, 0x2000, 0x4000, 0x2000, 0x2000, 0x4000, 0x2000, 0x1000};
    static const int wantR[10] = {0, 0, 1, 0, 1, 0, 1, 1, 0, 1};
    for (int i = 0; i < 10; i++) {
        cester_assert_uint_eq(wantSt[i], st[i]);
        cester_assert_int_eq(wantR[i], r[i]);
    }
    cester_assert_uint_eq(0x2000, reenabled);
    cester_assert_uint_eq(0, cb);
)

CESTER_TEST(event_mode_1000h, test_instance,
    uint32_t a = syscall_openEvent(0xf3000005, 1, 0x1000, eventCallback);
    uint32_t b = syscall_openEvent(0xf3000005, 1, 0x1000, 0);
    uint32_t c = syscall_openEvent(0xf3000005, 1, 0x3000, eventCallback);
    s_callbacks = 0;
    syscall_deliverEvent(0xf3000005, 1);
    uint32_t disabled = s_callbacks;
    syscall_enableEvent(a);
    syscall_enableEvent(b);
    syscall_enableEvent(c);
    syscall_deliverEvent(0xf3000005, 1);
    syscall_deliverEvent(0xf3000005, 1);
    uint32_t calls = s_callbacks;
    uint32_t sa = evStatus(a);
    uint32_t sb = evStatus(b);
    uint32_t sc = evStatus(c);
    int t = syscall_testEvent(a);
    // UnDeliverEvent leaves a ready event alone unless its mode is 2000h.
    EVCBS[a & 0xffff].status = 0x4000;
    syscall_undeliverEvent(0xf3000005, 1);
    uint32_t forced = evStatus(a);
    syscall_closeEvent(a);
    syscall_closeEvent(b);
    syscall_closeEvent(c);
    LOG("KOBJ mode 1000h disabled=%d calls=%d status=%x, no func %x, mode 3000h %x, test=%d, forced ready %x\n", disabled, calls, sa, sb, sc, t, forced);
    cester_assert_uint_eq(0, disabled);
    cester_assert_uint_eq(2, calls);
    cester_assert_uint_eq(0x2000, sa);
    cester_assert_uint_eq(0x2000, sb);
    cester_assert_uint_eq(0x2000, sc);
    cester_assert_int_eq(0, t);
    cester_assert_uint_eq(0x4000, forced);
)

// The calls take the low 16 bits of the handle as an index and check nothing:
// they return 1 for any handle, and past the table they act on whatever memory
// is there, here a buffer of the test's.
CESTER_TEST(event_invalid_handles, test_instance,
    static uint32_t raw[24];
    uint32_t idx = (PHYS(raw) - PHYS(EVCBS) + sizeof(struct EvCB) - 1) / sizeof(struct EvCB);
    volatile struct EvCB *fake = &EVCBS[idx];
    uint32_t h = syscall_openEvent(0xf3000006, 1, 0x2000, 0);
    int closeFree;
    int enFree;
    int disFree;
    int testFree;
    int waitFree;
    uint32_t low = h & 0xffff;
    int enLow = syscall_enableEvent(low);
    uint32_t lowStatus = evStatus(h);
    syscall_closeEvent(h);
    closeFree = syscall_closeEvent(h);
    enFree = syscall_enableEvent(h);
    disFree = K(disableEvent)(h);
    testFree = syscall_testEvent(h);
    waitFree = K(waitEvent)(h);
    uint32_t freeStatus = evStatus(h);
    LOG("KOBJ free handle %08x: close=%d enable=%d disable=%d test=%d wait=%d status=%x; index alone enables: %d %x\n", h, closeFree, enFree, disFree, testFree, waitFree, freeStatus, enLow, lowStatus);
    LOG("  index %x is at %08x, buffer %08x\n", idx, fake, raw);
    fake->status = 0x1234;
    int en = syscall_enableEvent(0xf1000000 | idx);
    uint32_t enStatus = fake->status;
    int dis = K(disableEvent)(0xf1000000 | idx);
    uint32_t disStatus = fake->status;
    fake->status = 0x4000;
    int test = syscall_testEvent(0xf1000000 | idx);
    uint32_t testStatus = fake->status;
    fake->status = 0x1234;
    int cl = syscall_closeEvent(0xf1000000 | idx);
    uint32_t clStatus = fake->status;
    LOG("  past the table: enable=%d %x disable=%d %x test=%d %x close=%d %x\n", en, enStatus, dis, disStatus, test, testStatus, cl, clStatus);
    uint32_t entries = EVCB_COUNT;
    cester_assert_uint_ge(idx, entries);
    cester_assert_int_eq(1, closeFree);
    cester_assert_int_eq(1, enFree);
    cester_assert_int_eq(1, disFree);
    cester_assert_int_eq(0, testFree);
    cester_assert_int_eq(0, waitFree);
    cester_assert_uint_eq(0, freeStatus);
    cester_assert_int_eq(1, enLow);
    cester_assert_uint_eq(0x2000, lowStatus);
    cester_assert_int_eq(1, en);
    cester_assert_uint_eq(0x2000, enStatus);
    cester_assert_int_eq(1, dis);
    cester_assert_uint_eq(0x1000, disStatus);
    cester_assert_int_eq(1, test);
    cester_assert_uint_eq(0x2000, testStatus);
    cester_assert_int_eq(1, cl);
    cester_assert_uint_eq(0, clStatus);
)

// Which words of a TCB OpenTh writes: the block is filled with a pattern
// first. SR keeps whatever was there, from an old thread or from power-up.
CESTER_TEST(open_th_leaves_sr_and_registers, test_instance,
    uint32_t slot = 0;
    while (slot < TCB_COUNT && TCBS[slot].flags != 0x1000) slot++;
    volatile uint32_t *t = (volatile uint32_t *)&TCBS[slot];
    static uint32_t saved[48];
    static uint32_t got[48];
    copyWords(saved, t, 0xc0);
    LOG("KOBJ OpenTh in slot %d, SR before %08x\n", slot, saved[0x94 / 4]);
    for (uint32_t i = 1; i < 48; i++) t[i] = 0xa5000000 + i;
    uint32_t h = K(openTh)(0x80111110, 0x80122220, 0x80133330);
    copyWords(got, t, 0xc0);
    int c = K(closeTh)(h);
    uint32_t closed = t[0];
    uint32_t reused = K(openTh)(0x80144440, 0x80155550, 0x80166660);
    uint32_t reusedSR = t[0x94 / 4];
    K(closeTh)(reused);
    int again = K(closeTh)(reused);
    copyWords(t, saved, 0xc0);
    uint32_t written = 0;
    for (uint32_t i = 1; i < 48; i++) {
        if (got[i] != 0xa5000000 + i) {
            LOG("  +%02x=%08x\n", i * 4, got[i]);
            written++;
        }
    }
    LOG("  handle=%08x status=%x, CloseTh=%d status=%x, reopened %08x SR=%08x, close twice=%d\n", h, got[0], c, closed, reused, reusedSR, again);
    cester_assert_uint_eq(0xff000000 | slot, h);
    cester_assert_uint_eq(0x4000, got[0]);
    cester_assert_uint_eq(0x1000, got[1]);
    cester_assert_uint_eq(0x80133330, got[0x78 / 4]);
    cester_assert_uint_eq(0x80122220, got[0x7c / 4]);
    cester_assert_uint_eq(0x80122220, got[0x80 / 4]);
    cester_assert_uint_eq(0x80111110, got[0x88 / 4]);
    cester_assert_uint_eq(5, written);
    cester_assert_int_eq(1, c);
    cester_assert_uint_eq(0x1000, closed);
    cester_assert_uint_eq(h, reused);
    cester_assert_uint_eq(0xa5000025, reusedSR);
    cester_assert_int_eq(1, again);
)

CESTER_TEST(open_th_until_full, test_instance,
    uint32_t h[16];
    uint32_t n = 0;
    uint32_t expected = freeThreads();
    while (n < 16) {
        h[n] = K(openTh)(0x80111110, 0x80122220, 0x80133330);
        if (h[n] == 0xffffffff) break;
        n++;
    }
    uint32_t last = h[n];
    for (uint32_t i = 0; i < n; i++) K(closeTh)(h[i]);
    uint32_t left = freeThreads();
    LOG("KOBJ OpenTh %d free of %d, %d opened from %08x, then %08x\n", expected, TCB_COUNT, n, h[0], last);
    cester_assert_uint_eq(expected, n);
    cester_assert_uint_eq(0xffffffff, last);
    cester_assert_uint_eq(left, expected);
    cester_assert_uint_eq(3, n);
)

// A real switch there and back, by ChangeTh and by the bare syscall. The new
// thread gets the registers of its TCB, among them one planted by hand.
CESTER_TEST(change_th, test_instance,
    uint32_t mask = getMask();
    uint32_t sr = getSR();
    enterCriticalSection();
    IMASK = 0;
    for (int i = 0; i < 8; i++) kobj_threadRegs[i] = 0;
    s_threadRuns = 0;
    uint32_t main = THREAD_MAIN;
    s_threadBack = main;
    uint32_t top = (uint32_t)&s_threadStack[250] & ~7;
    uint32_t h = K(openTh)((uint32_t)kobj_threadEntry, top, 0x80133330);
    volatile struct Thread *t = &TCBS[h & 0xffff];
    t->registers.GPR.n.t0 = 0x12345678;
    t->registers.SR = CURRENT_TCB->registers.SR;
    LOG("KOBJ ChangeTh from %08x to %08x with SR=%08x\n", main, h, t->registers.SR);
    int r = K(changeTh)(h);
    uint32_t runs = s_threadRuns;
    uint32_t inside = CURRENT_TCB == &TCBS[main & 0xffff];
    int r2 = changeThreadSubFunction((uint32_t)t);
    uint32_t back = kobj_threadRegs[7];
    K(closeTh)(h);
    IMASK = mask;
    setSR(sr);
    LOG("  returned %d, runs=%d, t0=%08x sp=%08x fp=%08x gp=%08x; syscall 3 returned %d, in the thread %d\n", r, runs, kobj_threadRegs[0], kobj_threadRegs[1], kobj_threadRegs[2], kobj_threadRegs[3], r2, back);
    cester_assert_int_eq(1, r);
    cester_assert_uint_eq(1, runs);
    cester_assert_uint_eq(1, inside);
    cester_assert_uint_eq(0x12345678, kobj_threadRegs[0]);
    cester_assert_uint_eq(top, kobj_threadRegs[1]);
    cester_assert_uint_eq(top, kobj_threadRegs[2]);
    cester_assert_uint_eq(0x80133330, kobj_threadRegs[3]);
    cester_assert_int_eq(1, r2);
    cester_assert_uint_eq(1, back);
)

// EnterCriticalSection returns 1 only if the caller had both SR bit 0 and
// bit 10 set, and clears both; ExitCriticalSection sets both and leaves every
// other caller-saved register alone.
CESTER_TEST(critical_section, test_instance,
    uint32_t mask = getMask();
    IMASK = 0;
    uint32_t base = getSR() & ~0x43f;
    static const uint32_t bits[4] = {0x401, 0x400, 0x001, 0x000};
    struct SyscallRegs in[4];
    struct SyscallRegs out[4];
    struct SyscallRegs none;
    for (int i = 0; i < 4; i++) in[i] = doSyscall(1, base | bits[i]);
    for (int i = 0; i < 4; i++) out[i] = doSyscall(2, base | bits[i]);
    none = doSyscall(0, base | 0x401);
    IMASK = mask;
    LOG("KOBJ critical section\n");
    for (int i = 0; i < 4; i++) LOG("  enter SR %08x to %08x, v0=%x, changed registers %08x\n", in[i].srIn, in[i].srOut, in[i].v0, in[i].changed);
    for (int i = 0; i < 4; i++) LOG("  exit SR %08x to %08x, v0=%x, changed registers %08x\n", out[i].srIn, out[i].srOut, out[i].v0, out[i].changed);
    LOG("  syscall 0 SR %08x to %08x, changed registers %08x\n", none.srIn, none.srOut, none.changed);
    for (int i = 0; i < 4; i++) {
        uint32_t want = i == 0;
        cester_assert_uint_eq(want, in[i].v0);
        cester_assert_uint_eq(4, in[i].changed);
        cester_assert_uint_eq(base, in[i].srOut);
        cester_assert_uint_eq(0, out[i].changed);
        cester_assert_uint_eq(base | 0x401, out[i].srOut);
    }
    cester_assert_uint_eq(0, none.changed);
    cester_assert_uint_eq(base | 0x401, none.srOut);
)

CESTER_TEST(unknown_syscall_delivers_event, test_instance,
    uint32_t h = syscall_openEvent(0xf0000010, 0x4000, 0x2000, 0);
    syscall_enableEvent(h);
    struct SyscallRegs none = doSyscall(0, getSR());
    int before = syscall_testEvent(h);
    struct SyscallRegs r = doSyscall(4, getSR());
    int four = syscall_testEvent(h);
    doSyscall(0x80000000, getSR());
    int big = syscall_testEvent(h);
    syscall_closeEvent(h);
    LOG("KOBJ syscall 0: event=%d changed=%x; 4: event=%d changed=%x; 80000000h: event=%d\n", before, none.changed, four, r.changed, big);
    cester_assert_int_eq(0, before);
    cester_assert_int_eq(1, four);
    cester_assert_int_eq(1, big);
    cester_assert_uint_eq(0, r.changed);
)

// SysEnqIntRP inserts at the head. SysDeqIntRP removes an element from any
// place in the chain and returns it, or 0 when it is not there.
CESTER_TEST(enqueue_and_dequeue_anywhere, test_instance,
    static struct HandlerInfo n[4];
    uint32_t sr = getSR();
    LOG("KOBJ SysEnqIntRP and SysDeqIntRP\n");
    for (uint32_t p = 0; p < 4; p++) {
        enterCriticalSection();
        for (int i = 0; i < 4; i++) {
            n[i].next = (void *)0x1234;
            n[i].handler = 0;
            n[i].verifier = 0;
        }
        struct Chain before = walkChain(p);
        uint32_t enq = 0;
        for (int i = 0; i < 3; i++) enq |= syscall_sysEnqIntRP(p, &n[i]);
        struct Chain full = walkChain(p);
        uint32_t absent = syscall_sysDeqIntRP(p, &n[3]);
        uint32_t middle = syscall_sysDeqIntRP(p, &n[1]);
        struct Chain two = walkChain(p);
        uint32_t oldest = syscall_sysDeqIntRP(p, &n[0]);
        struct Chain one = walkChain(p);
        uint32_t head = syscall_sysDeqIntRP(p, &n[2]);
        struct Chain after = walkChain(p);
        uint32_t again = syscall_sysDeqIntRP(p, &n[2]);
        // Whatever the calls did, put the original chain back.
        chainHead(p)->first = (struct HandlerInfo *)before.nodes[0];
        if (!before.count) chainHead(p)->first = 0;
        for (uint32_t i = 0; i < before.count; i++) before.nodes[i]->next = i + 1 < before.count ? (struct HandlerInfo *)before.nodes[i + 1] : 0;
        setSR(sr);
        LOG("  prio %d: enqueue returns %x, %d to %d elements; absent %08x; middle %08x want %08x, %d left; last added first %08x want %08x, %d left; head %08x want %08x, %d left; twice %08x\n", p, enq, before.count, full.count, absent, middle, &n[1], two.count, oldest, &n[0], one.count, head, &n[2], after.count, again);
        cester_assert_uint_eq(0, enq);
        cester_assert_uint_eq(before.count + 3, full.count);
        cester_assert_ptr_equal((void *)&n[2], (void *)full.nodes[0]);
        cester_assert_ptr_equal((void *)&n[1], (void *)full.nodes[1]);
        cester_assert_ptr_equal((void *)&n[0], (void *)full.nodes[2]);
        cester_assert_uint_eq(0, absent);
        cester_assert_uint_eq((uint32_t)&n[1], middle);
        cester_assert_uint_eq(before.count + 2, two.count);
        cester_assert_ptr_equal((void *)&n[2], (void *)two.nodes[0]);
        cester_assert_ptr_equal((void *)&n[0], (void *)two.nodes[1]);
        cester_assert_uint_eq((uint32_t)&n[0], oldest);
        cester_assert_uint_eq(before.count + 1, one.count);
        cester_assert_uint_eq((uint32_t)&n[2], head);
        cester_assert_uint_eq(before.count, after.count);
        for (uint32_t i = 0; i < before.count; i++) cester_assert_ptr_equal((void *)before.nodes[i], (void *)after.nodes[i]);
        cester_assert_uint_eq(0, again);
    }
)

// A(A2h) puts two elements at the head of priority 0, and A(A3h) takes them out,
// also when another element was added in front of them.
CESTER_TEST(cd_handlers_enqueue_and_dequeue, test_instance,
    static struct HandlerInfo n;
    uint32_t sr = getSR();
    enterCriticalSection();
    struct Chain before = walkChain(0);
    syscall_dequeueCDRomHandlers();
    struct Chain none = walkChain(0);
    syscall_enqueueCDRomHandlers();
    struct Chain with = walkChain(0);
    n.next = 0;
    n.handler = 0;
    n.verifier = 0;
    syscall_sysEnqIntRP(0, &n);
    syscall_dequeueCDRomHandlers();
    struct Chain front = walkChain(0);
    syscall_sysDeqIntRP(0, &n);
    struct Chain gone = walkChain(0);
    // put the original chain back
    chainHead(0)->first = before.count ? (struct HandlerInfo *)before.nodes[0] : 0;
    for (uint32_t i = 0; i < before.count; i++) before.nodes[i]->next = i + 1 < before.count ? (struct HandlerInfo *)before.nodes[i + 1] : 0;
    setSR(sr);
    LOG("KOBJ CD handlers: %d at start, %d without, %d with, %d after a removal behind a newer element, %d at the end\n",
        before.count, none.count, with.count, front.count, gone.count);
    cester_assert_uint_eq(none.count + 2, with.count);
    cester_assert_uint_eq(none.count + 1, front.count);
    cester_assert_ptr_equal((void *)&n, (void *)front.nodes[0]);
    cester_assert_uint_eq(none.count, gone.count);
    for (uint32_t i = 0; i < none.count; i++) cester_assert_ptr_equal((void *)none.nodes[i], (void *)gone.nodes[i]);
)

// The word at +8 is called first; the word at +4 only if that returned
// nonzero, with the value in a0. A syscall is enough to run priority 0.
CESTER_TEST(handler_calling_order, test_instance,
    static struct HandlerInfo n;
    n.handler = probeSecond;
    n.verifier = probeFirst;
    n.padding = 0;
    s_firstCalls = 0;
    s_secondCalls = 0;
    s_firstReturn = 0;
    // An interrupt would walk the chain too, and count as a call.
    uint32_t mask = getMask();
    IMASK = 0;
    syscall_sysEnqIntRP(0, &n);
    doSyscall(0, getSR());
    uint32_t f0 = s_firstCalls;
    uint32_t q0 = s_secondCalls;
    s_firstReturn = 0x1234;
    doSyscall(0, getSR());
    uint32_t f1 = s_firstCalls;
    uint32_t q1 = s_secondCalls;
    uint32_t arg = s_secondArg;
    syscall_sysDeqIntRP(0, &n);
    IMASK = mask;
    LOG("KOBJ handler: returning 0 first=%d second=%d; returning 1234h first=%d second=%d arg=%x\n", f0, q0, f1, q1, arg);
    cester_assert_uint_eq(1, f0);
    cester_assert_uint_eq(0, q0);
    cester_assert_uint_eq(2, f1);
    cester_assert_uint_eq(1, q1);
    cester_assert_uint_eq(0x1234, arg);
)

// ChangeClearRCnt with 1 makes the timer handler acknowledge and leave, so
// DefInt never runs. With 0 the interrupt stays pending for DefInt, which
// delivers its own event and acknowledges only what SetIrqAutoAck enabled.
CESTER_TEST(default_irq_handlers, test_instance,
    LOG("KOBJ default handlers\n");
    for (uint32_t t = 0; t < 4; t++) {
        struct IrqRun clear = raiseIrq(t, 1, 0);
        struct IrqRun none = raiseIrq(t, 0, 0);
        struct IrqRun ack = raiseIrq(t, 0, 1);
        uint32_t bit = t == 3 ? 1 : 0x10 << t;
        cester_assert_int_eq(1, clear.rcnt);
        cester_assert_int_eq(0, clear.defInt);
        cester_assert_uint_eq(0, clear.reached);
        cester_assert_uint_eq(0, clear.pending);
        cester_assert_int_eq(1, none.rcnt);
        cester_assert_int_eq(1, none.defInt);
        cester_assert_uint_eq(3, none.reached);
        cester_assert_uint_eq(bit, none.pending);
        cester_assert_int_eq(1, ack.rcnt);
        cester_assert_int_eq(1, ack.defInt);
        cester_assert_uint_eq(1, ack.reached);
        cester_assert_uint_eq(0, ack.pending);
        cester_assert_int_eq(0, none.tmr2Class);
    }
)

CESTER_TEST(change_clear_rcnt_returns_old, test_instance,
    int orig[4];
    int a[4];
    int b[4];
    for (int t = 0; t < 4; t++) {
        orig[t] = syscall_setTimerAutoAck(t, 0x55 + t);
        a[t] = syscall_setTimerAutoAck(t, 0);
        b[t] = syscall_setTimerAutoAck(t, orig[t]);
    }
    LOG("KOBJ ChangeClearRCnt");
    for (int t = 0; t < 4; t++) LOG(" t%d: at start %d, then %x, then %x;", t, orig[t], a[t], b[t]);
    LOG("\n");
    for (int t = 0; t < 4; t++) {
        cester_assert_int_eq(0x55 + t, a[t]);
        cester_assert_int_eq(0, b[t]);
    }
)

// Only flag bits 0, 4 and 12 matter, and only the low 16 bits of t.
CESTER_TEST(init_timer, test_instance,
    static const uint16_t flags[20] = {0, 0x0001, 0x0010, 0x1000, 0x0011, 0x1001, 0x1010, 0x1011, 0x0002, 0x0004, 0x0008, 0x0020, 0x0040, 0x0080, 0x0100, 0x0200, 0x0400, 0x0800, 0x2000, 0xffff};
    uint32_t sr = getSR();
    enterCriticalSection();
    LOG("KOBJ init_timer\n");
    for (uint32_t t = 0; t < 3; t++) {
        uint32_t base = 0x1f801100 + t * 16;
        for (int i = 0; i < 20; i++) {
            HW_U16(base + 4) = 0;
            HW_U16(base + 8) = 0;
            int r = syscall_initTimer(t, 0x4321 + i, flags[i]);
            uint32_t mode = HW_U16(base + 4) & 0x3ff;
            uint32_t target = HW_U16(base + 8);
            uint32_t want = flags[i] & 0x10 ? 0x49 : 0x48;
            if (!(flags[i] & 1)) want |= 0x100;
            if (flags[i] & 0x1000) want |= 0x10;
            LOG("  t=%d flags=%04x: %d mode=%03x reload=%04x\n", t, flags[i], r, mode, target);
            cester_assert_int_eq(1, r);
            cester_assert_uint_eq(want, mode);
            cester_assert_uint_eq(0x4321 + i, target);
        }
        HW_U16(base + 4) = 0;
        HW_U16(base + 8) = 0;
    }
    static const uint32_t others[4] = {3, 0xffff, 0x10003, 0xf2000003};
    for (int i = 0; i < 4; i++) {
        int r = syscall_initTimer(others[i], 0x1234, 0);
        uint32_t t0 = HW_U16(0x1f801108) | HW_U16(0x1f801118) | HW_U16(0x1f801128);
        LOG("  t=%x: %d, reload registers %x\n", others[i], r, t0);
        cester_assert_int_eq(0, r);
        cester_assert_uint_eq(0, t0);
    }
    int root = syscall_initTimer(0xf2000001, 0x1234, 0);
    uint32_t reload = HW_U16(0x1f801118);
    HW_U16(0x1f801114) = 0;
    HW_U16(0x1f801118) = 0;
    setSR(sr);
    LOG("  t=f2000001: %d reload=%x\n", root, reload);
    cester_assert_int_eq(1, root);
    cester_assert_uint_eq(0x1234, reload);
)

CESTER_TEST(get_and_restart_timer, test_instance,
    LOG("KOBJ get_timer and restart_timer\n");
    for (uint32_t t = 0; t < 3; t++) {
        volatile uint16_t *count = &HW_U16(0x1f801100 + t * 16);
        HW_U16(0x1f801104 + t * 16) = 0;
        *count = 0x4000;
        uint32_t a = *count;
        uint32_t got = syscall_getTimer(t);
        uint32_t b = *count;
        *count = 0xc000;
        int r = syscall_restartTimer(t);
        uint32_t after = *count;
        LOG("  t=%d: %x get_timer=%x %x, restart_timer=%d count=%x\n", t, a, got, b, r, after);
        cester_assert_uint_ge(got, a);
        cester_assert_uint_le(got, b);
        cester_assert_uint_ge(a, 0x4000);
        cester_assert_uint_lt(b, 0x5000);
        cester_assert_int_eq(1, r);
        cester_assert_uint_lt(after, 0x1000);
    }
    int g3 = syscall_getTimer(3);
    int g4 = syscall_getTimer(0xffff);
    int r3 = syscall_restartTimer(3);
    int r4 = syscall_restartTimer(0xffff);
    HW_U16(0x1f801100) = 0x4000;
    int g0 = syscall_getTimer(0x10000);
    LOG("  t=3: get=%d restart=%d; t=ffff: get=%d restart=%d; t=10000: get=%x\n", g3, r3, g4, r4, g0);
    cester_assert_int_eq(0, g3);
    cester_assert_int_eq(0, g4);
    cester_assert_int_eq(0, r3);
    cester_assert_int_eq(0, r4);
    cester_assert_int_ge(g0, 0x4000);
    cester_assert_int_lt(g0, 0x5000);
)

CESTER_TEST(timer_irq_mask, test_instance,
    static const uint32_t bits[4] = {0x10, 0x20, 0x40, 0x01};
    uint32_t mask = getMask();
    uint32_t sr = getSR();
    enterCriticalSection();
    uint32_t en[6];
    uint32_t dis[6];
    int re[6];
    int rd[6];
    for (uint32_t t = 0; t < 6; t++) {
        IMASK = 0;
        re[t] = syscall_enableTimerIRQ(t);
        en[t] = getMask();
        IMASK = 0x7ff;
        rd[t] = syscall_disableTimerIRQ(t);
        dis[t] = getMask();
    }
    IMASK = mask;
    setSR(sr);
    LOG("KOBJ timer interrupt mask\n");
    for (uint32_t t = 0; t < 6; t++) LOG("  t=%d: enable=%d mask 0 to %x, disable=%d mask 7ff to %x\n", t, re[t], en[t], rd[t], dis[t]);
    for (uint32_t t = 0; t < 4; t++) {
        int want = t < 3;
        cester_assert_int_eq(want, re[t]);
        cester_assert_uint_eq(bits[t], en[t]);
        cester_assert_int_eq(1, rd[t]);
        cester_assert_uint_eq(0x7ff & ~bits[t], dis[t]);
    }
)

CESTER_MAYBE_TEST(get_system_info, test_instance,
    LOG("KOBJ GetSystemInfo\n");
    uint32_t have = hasGetSystemInfo();
    if (!have) LOG("  no such call in this kernel\n");
    // The date and the version string vary by ROM; the oracle for both is the
    // ROM header itself, which is what GetSystemInfo reads. The values that do
    // not vary are checked exactly.
    uint32_t romDate = HW_U32(0xbfc00100);
    static const uint32_t want[17] = {0, 3, 0, 0, 0, 2048, 0, 0x400, 0, 0x200, 0, 0, 1, 1, 1, 0, 0};
    for (uint32_t i = 0; have && i < 17; i++) {
        uint32_t v = K(getSystemInfo)(i);
        LOG("  %02x: %08x\n", i, v);
        if (i == 0) {
            cester_assert_uint_eq(romDate, v);
        } else if (i == 2) {
            // The maker string, in the ROM header just after the date word.
            cester_assert_uint_eq(0xbfc0012c, v);
            cester_assert_int_ge((uint8_t)(*(const char *)v) - 0x20, 0);
            if (romDate == 0x19951204) cester_assert_int_eq(1, streq((const char *)v, "CEX-3000/1001/1002 by K.S."));
        } else {
            cester_assert_uint_eq(want[i], v);
        }
    }
    if (have) {
        uint32_t last = K(getSystemInfo)(0xffffffff);
        cester_assert_uint_eq(0, last);
        // Index 5 is computed from the word at 60h.
        uint32_t ram = HW_U32(0x80000060);
        HW_U32(0x80000060) = 8;
        uint32_t eight = K(getSystemInfo)(5);
        HW_U32(0x80000060) = ram;
        LOG("  05 with 8 at 60h: %d, the word was %d\n", eight, ram);
        cester_assert_uint_eq(8192, eight);
    }
    // Every retail date is a plausible BCD YYYYMMDD.
    uint32_t year = romDate >> 16;
    LOG("  ROM date %08x\n", romDate);
    cester_assert_uint_ge(year, 0x1994);
    cester_assert_uint_le(year, 0x2001);
)

// A changed entry in any of the three tables takes effect on the next call.
CESTER_MAYBE_TEST(jump_tables, test_instance,
    volatile uint32_t *b0 = K(getB0Table)();
    volatile uint32_t *c0 = K(getC0Table)();
    LOG("KOBJ tables B0=%08x C0=%08x; C(06h)=%08x C(0Eh)=%08x B(24h)=%08x A(57h)=%08x\n", b0, c0, c0[6], c0[0x0e], b0[0x24], A0_TABLE[0x57]);
    uint32_t a = A0_TABLE[0x57];
    uint32_t b = b0[0x24];
    uint32_t c = c0[0x0e];
    uint32_t plainA = K(returnsZero)();
    uint32_t plainC = K(returnsZeroC)();
    A0_TABLE[0x57] = (uint32_t)tableMarker;
    b0[0x24] = (uint32_t)tableMarker;
    c0[0x0e] = (uint32_t)tableMarker;
    uint32_t hookedA = K(returnsZero)();
    uint32_t hookedB = K(unusedB24)();
    uint32_t hookedC = K(returnsZeroC)();
    A0_TABLE[0x57] = a;
    b0[0x24] = b;
    c0[0x0e] = c;
    LOG("  plain A=%x C=%x, hooked A=%x B=%x C=%x\n", plainA, plainC, hookedA, hookedB, hookedC);
    cester_assert_uint_eq(0x874, PHYS(b0));
    cester_assert_uint_eq(0x674, PHYS(c0));
    cester_assert_uint_eq(0, plainA);
    cester_assert_uint_eq(0, plainC);
    cester_assert_uint_eq(0x600dca11, hookedA);
    cester_assert_uint_eq(0x600dca11, hookedB);
    cester_assert_uint_eq(0x600dca11, hookedC);
    // C(06h) is the address in the vector at 80h, C(02h) the one to call.
    uint32_t handler = c0[6];
    uint32_t vector = HW_U32(0x80000084) & 0xffff;
    LOG("  handler %x, vector jumps to %x\n", handler, vector);
    cester_assert_uint_eq(hasGetSystemInfo() ? 0xc80 : 0xc50, handler);
    cester_assert_uint_eq(handler, vector);
)

// PAD_init2 takes two type values and nothing else; it starts the pads, which
// puts one element in chain 2 for StopPAD2 to take out.
CESTER_TEST(pad_init2_types, test_instance,
    static const uint32_t types[7] = {0, 1, 2, 0x10000000, 0x10000001, 0x20000002, 0x80000000};
    static uint32_t dest;
    uint32_t mask = getMask();
    uint32_t sr = getSR();
    int old = syscall_setTimerAutoAck(3, 1);
    enterCriticalSection();
    IMASK = 0;
    LOG("KOBJ PAD_init2\n");
    for (int i = 0; i < 7; i++) {
        uint32_t before = walkChain(2).count;
        int r = K(padInit2)(types[i], &dest, 0, 0);
        uint32_t after = walkChain(2).count;
        LOG("  type %08x: %d, chain 2 from %d to %d\n", types[i], r, before, after);
        cester_assert_int_eq(0, r);
        cester_assert_uint_eq(before, after);
    }
    for (uint32_t i = 0; i < 2; i++) {
        uint32_t before = walkChain(2).count;
        dest = 0x5a5a5a5a;
        int r = K(padInit2)(0x20000000 + i, &dest, 0, 0);
        struct Chain c = walkChain(2);
        uint32_t masked = getMask();
        for (volatile uint32_t j = 0; j < 300000 && *(volatile uint32_t *)&dest == 0x5a5a5a5a; j++);
        uint32_t buttons = *(volatile uint32_t *)&dest;
        syscall_stopPad();
        uint32_t after = walkChain(2).count;
        int flag = syscall_setTimerAutoAck(3, 1);
        LOG("  type %08x: %d, chain 2 from %d to %d, I_MASK=%x, buttons=%08x, after StopPAD2 %d, vblank flag %d\n", 0x20000000 + i, r, before, c.count, masked, buttons, after, flag);
        enterCriticalSection();
        IMASK = 0;
        cester_assert_int_eq(2, r);
        cester_assert_uint_eq(before + 1, c.count);
        cester_assert_uint_ne(0x5a5a5a5a, buttons);
        cester_assert_uint_eq(before, after);
    }
    syscall_setTimerAutoAck(3, old);
    IREG = 0;
    IMASK = mask;
    setSR(sr);
)

// SetConf frees every event, thread and chain element and builds the kernel's
// own set again, so this is the state without any loader's traces. Every case
// from here on runs after it.
CESTER_TEST(set_conf, test_instance,
    uint32_t ev = 0;
    uint32_t th = 0;
    uint32_t stack = 0;
    uint32_t ev2 = 0;
    uint32_t th2 = 0;
    uint32_t stack2 = 0;
    K(getConf)(&ev, &th, &stack);
    // Counts taken from the tables: what GetConf reports was set by whoever
    // started the program, and may never have been set at all.
    ev = EVCB_COUNT;
    th = TCB_COUNT;
    uint32_t mask = getMask();
    uint32_t sr = getSR();
    enterCriticalSection();
    IREG = 0;
    IMASK = 0x471;
    // Things for SetConf to throw away: an event, a thread, an element in each
    // chain, and cleared ChangeClearRCnt flags.
    syscall_openEvent(0xf3000007, 1, 0x2000, 0);
    uint32_t thread = K(openTh)(0x80111110, 0x80122220, 0x80133330);
    static struct HandlerInfo junk[4];
    int found = 0;
    for (int i = 0; i < 4; i++) {
        junk[i].handler = 0;
        junk[i].verifier = 0;
        junk[i].padding = 0;
        syscall_sysEnqIntRP(i, &junk[i]);
        struct Chain c = walkChain(i);
        if (c.count && ((uint32_t)c.nodes[0] & 0x1fffff) == ((uint32_t)&junk[i] & 0x1fffff)) found++;
        syscall_setTimerAutoAck(i, 0);
    }
    // The unused part of the kernel heap, where two more threads will go.
    volatile uint32_t *heap = (volatile uint32_t *)(TABLES[T_TCB].base + TABLES[T_TCB].size);
    for (int i = 0; i < 0x100; i++) heap[i] = 0xa5a5a5a5;
    LOG("KOBJ SetConf(20h, 6, 801fff00h)\n");
    K(setConf)(0x20, 6, 0x801fff00);
    uint32_t srAfter = getSR();
    uint32_t maskAfter = getMask();
    K(getConf)(&ev2, &th2, &stack2);
    struct KernelTable t[T_COUNT];
    copyWords(t, TABLES, sizeof(t));
    for (int i = 0; i < T_COUNT; i++) LOG("  [%03x] base=%08x size=%x\n", 0x100 + i * 8, t[i].base, t[i].size);
    LOG("  GetConf events=%x threads=%x stack=%08x, SR=%08x I_MASK 471 to %x\n", ev2, th2, stack2, srAfter, maskAfter);
    dumpEvents();
    dumpChains("fresh");
    int flags[4];
    for (int i = 0; i < 4; i++) flags[i] = syscall_setTimerAutoAck(i, 1);
    LOG("  ChangeClearRCnt flags %d %d %d %d\n", flags[0], flags[1], flags[2], flags[3]);
    for (uint32_t i = 0; i < TCB_COUNT; i++) LOG("  TCB %d: status=%04x word4=%08x SR=%08x\n", i, TCBS[i].flags, TCBS[i].flags2, TCBS[i].registers.SR);
    uint32_t lastStatus = TCBS[5].flags;
    uint32_t usedThreads = 0;
    for (uint32_t i = 0; i < TCB_COUNT; i++) usedThreads += TCBS[i].flags != 0x1000;
    uint32_t lastSR = TCBS[5].registers.SR;
    struct Chain c0 = walkChain(0);
    struct Chain c1 = walkChain(1);
    struct Chain c2 = walkChain(2);
    struct Chain c3 = walkChain(3);
    uint32_t got[4] = {0, 0, 0, 0};
    if (c0.count == 3) {
        got[0] = (uint32_t)c0.nodes[0]->verifier;
        got[1] = (uint32_t)c0.nodes[0]->handler;
        got[2] = (uint32_t)c0.nodes[1]->verifier;
        got[3] = (uint32_t)c0.nodes[1]->handler;
    }
    // CdromDmaIrqFunc1 and 2, CdromIoIrqFunc1 and 2.
    uint32_t want[4] = {A0_TABLE[0x91], A0_TABLE[0x93], A0_TABLE[0x90], A0_TABLE[0x92]};
    LOG("  A(91h)=%08x A(93h)=%08x A(90h)=%08x A(92h)=%08x\n", want[0], want[1], want[2], want[3]);
    static const uint32_t specs[5] = {0x10, 0x20, 0x40, 0x80, 0x8000};
    uint32_t used = EVCB_COUNT - freeEvents();
    uint32_t opened = 0;
    for (uint32_t i = 0; i < 5; i++) {
        opened += EVCBS[i].class_ == 0xf0000003 && EVCBS[i].spec == specs[i] && EVCBS[i].mode == 0x2000 && EVCBS[i].status == 0x2000;
    }
    enterCriticalSection();
    K(setConf)(ev, th, stack);
    enterCriticalSection();
    uint32_t sizeBack = TABLES[T_EVCB].size;
    IMASK = mask;
    setSR(sr);
    cester_assert_int_eq(4, found);
    cester_assert_uint_ne(0xffffffff, thread);
    cester_assert_uint_eq(1, usedThreads);
    cester_assert_uint_eq(0x20, ev2);
    cester_assert_uint_eq(6, th2);
    cester_assert_uint_eq(0x801fff00, stack2);
    cester_assert_uint_eq(0x20 * 0x1c, t[T_EVCB].size);
    cester_assert_uint_eq(6 * 0xc0, t[T_TCB].size);
    cester_assert_uint_eq(ev * 0x1c, sizeBack);
    // It comes back with interrupts on and the timer and vblank ones masked.
    cester_assert_uint_eq(0x401, srAfter & 0x401);
    cester_assert_uint_eq(0x400, maskAfter);
    // The new blocks are not cleared: only their status is written.
    cester_assert_uint_eq(0x1000, lastStatus);
    cester_assert_uint_eq(0xa5a5a5a5, lastSR);
    cester_assert_uint_eq(5, used);
    cester_assert_uint_eq(5, opened);
    for (int i = 0; i < 4; i++) cester_assert_int_eq(1, flags[i]);
    cester_assert_uint_eq(3, c0.count);
    for (int i = 0; i < 4; i++) cester_assert_uint_eq(want[i], got[i]);
    cester_assert_uint_eq(4, c1.count);
    cester_assert_uint_eq(0, c2.count);
    cester_assert_uint_eq(1, c3.count);
)

// Priority 2 is empty until StartPAD2 or StartCARD2 fills it, and the card's
// own element is in priority 1 only while a card is being accessed.
CESTER_TEST(pad_and_card_elements, test_instance,
    static uint8_t pads[2][0x22];
    uint32_t mask = getMask();
    uint32_t sr = getSR();
    enterCriticalSection();
    LOG("KOBJ pads and cards\n");
    int ip = K(initPad)(pads[0], 0x22, pads[1], 0x22);
    uint32_t p0 = walkChain(2).count;
    int sp = K(startPad)();
    // Again while it is running: some games repeat the call until it is not 0.
    int again = K(startPad)();
    enterCriticalSection();
    uint32_t p1 = walkChain(2).count;
    syscall_stopPad();
    enterCriticalSection();
    uint32_t p2 = walkChain(2).count;
    int ic = K(initCard)(0);
    int sc = K(startCard)();
    enterCriticalSection();
    uint32_t k1 = walkChain(1).count;
    uint32_t k2 = walkChain(2).count;
    LOG("  InitPAD2=%d chain2=%d, StartPAD2=%d then %d chain2=%d, StopPAD2 chain2=%d\n", ip, p0, sp, again, p1, p2);
    LOG("  InitCARD2=%d StartCARD2=%d chain1=%d chain2=%d, now _card_info\n", ic, sc, k1, k2);
    uint32_t most = 0;
    uint32_t element = 0;
    int tries = 0;
    int info = 0;
    // The access can be too short to see from here, so try a few times.
    for (int t = 0; t < 8 && most < 5; t++) {
        info = K(cardInfo)(0);
        leaveCriticalSection();
        for (uint32_t i = 0; i < 200000; i++) {
            struct Chain c = walkChain(1);
            if (c.count > most) {
                most = c.count;
                element = (uint32_t)c.nodes[0];
            }
        }
        enterCriticalSection();
        tries++;
    }
    uint32_t settled = walkChain(1).count;
    int xc = K(stopCard)();
    enterCriticalSection();
    uint32_t x1 = walkChain(1).count;
    uint32_t x2 = walkChain(2).count;
    syscall_setTimerAutoAck(3, 1);
    IMASK = mask;
    IREG = 0;
    setSR(sr);
    LOG("  _card_info=%d, %d tries: chain1 up to %d, head then %08x, %d at the end\n", info, tries, most, element, settled);
    LOG("  StopCARD2=%d chain1=%d chain2=%d\n", xc, x1, x2);
    cester_assert_int_eq(1, ip);
    cester_assert_int_eq(1, sp);
    cester_assert_int_eq(1, again);
    cester_assert_uint_eq(0, p0);
    cester_assert_uint_eq(1, p1);
    cester_assert_uint_eq(0, p2);
    cester_assert_uint_eq(4, k1);
    cester_assert_uint_eq(1, k2);
    cester_assert_uint_eq(5, most);
    cester_assert_uint_eq(4, settled);
    cester_assert_uint_eq(4, x1);
    cester_assert_uint_eq(0, x2);
)

// The kernel's CD code has a delay loop that stores its counter, 0 to 3, at
// address 0, so the vector copy there loses its first word to a 3. Last, and
// after SetConf: it needs the kernel's CD handlers in chain 0.
CESTER_TEST(cd_init_overwrites_address_0, test_instance,
    uint32_t mask = getMask();
    uint32_t sr = getSR();
    uint32_t before[4];
    uint32_t after[4];
    enterCriticalSection();
    uint32_t original = HW_U32(0x80000000);
    HW_U32(0x80000000) = 0x3c1a0000;
    copyWords(before, (void *)0x80000000, 16);
    LOG("KOBJ CdInitSubFunc\n");
    int r = syscall_cdromInnerInit();
    enterCriticalSection();
    copyWords(after, (void *)0x80000000, 16);
    IMASK = mask;
    HW_U32(0x80000000) = original;
    setSR(sr);
    LOG("  returned %d, words %08x %08x %08x %08x to %08x %08x %08x %08x\n", r, before[0], before[1], before[2], before[3], after[0], after[1], after[2], after[3]);
    cester_assert_uint_eq(0x3c1a0000, before[0]);
    cester_assert_uint_eq(3, after[0]);
    for (int i = 1; i < 4; i++) cester_assert_uint_eq(before[i], after[i]);
)
