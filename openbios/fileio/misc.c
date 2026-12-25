/*

MIT License

Copyright (c) 2020 PCSX-Redux authors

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
#include "common/psxlibc/ctype.h"
#include "common/psxlibc/device.h"
#include "common/psxlibc/ioctl.h"
#include "common/psxlibc/setjmp.h"
#include "common/psxlibc/stdio.h"
#include "common/psxlibc/string.h"
#include "common/syscalls/syscalls.h"
#include "openbios/fileio/fileio.h"
#include "openbios/kernel/globals.h"
#include "openbios/kernel/setjmp.h"
#include "openbios/main/main.h"
#include "openbios/tty/tty.h"

static struct File s_files[16];
static struct Device s_devices[10];
struct File *g_firstFile;
static int s_deviceStatus;
static int s_stopOnEscape;

uint32_t psxerrno = PSXENOERR;

void setupFileIO(int installTTY) {
    __globals.files = s_files;
    __globals.filesSize = sizeof(s_files);
    __globals.devices = s_devices;
    __globals.devicesSize = sizeof(s_devices);
    g_cachedInstallTTY = installTTY;
    safeMemZero((uint8_t *)s_files, sizeof(s_files));
    POST = 1;
    installStdIo(installTTY);
    POST = 2;
    g_firstFile = NULL;
    s_deviceStatus = 0;
    syscall_addCDRomDevice();
    syscall_addMemoryCardDevice();
}

int getDeviceStatus() { return s_deviceStatus; }
void setDeviceStatus(int deviceStatus) { s_deviceStatus = deviceStatus; }

void printInstalledDevices() {
    struct Device *ptr;
    for (ptr = s_devices; ptr < s_devices + sizeof(s_devices) / sizeof(s_devices[0]); ptr++) {
        if (ptr->name) romsyscall_printf("\t%s:\t%s\n", ptr->name, ptr->desc);
    }
}

struct Device *findDevice(const char *name) {
    struct Device *ptr;
    for (ptr = s_devices; ptr < s_devices + sizeof(s_devices) / sizeof(s_devices[0]); ptr++) {
        if (ptr->name && !syscall_strcmp(ptr->name, name)) return ptr;
    }

    s_stopOnEscape = 0;
    romsyscall_printf("%s is not known device\n", name);
    romsyscall_printf("Known devices are:\n");
    printInstalledDevices();
    return NULL;
}

int removeDevice(const char *name) {
    struct Device *ptr;
    const struct Device *const end = s_devices + sizeof(s_devices) / sizeof(s_devices[0]);

    for (ptr = s_devices; ptr < end; ptr++) {
        if (ptr->name && (syscall_strcmp(name, ptr->name) == 0)) {
            ptr->deinit();
            ptr->name = NULL;
            return 1;
        }
    }
    return 0;
}

__attribute__((section(".ramtext"))) struct File *getFileFromHandle(int fd) {
    if ((fd >= 0) && (fd < (sizeof(s_files) / sizeof(s_files[0])))) {
        return s_files + fd;
    }

    return NULL;
}

void ioabortraw(int code) { psxlongjmp(&g_ioAbortJmpBuf, code); }

void ioAbortWithMsg(const char *msg1, const char *msg2) {
    romsyscall_printf("ioabort exit:%s %s\n", msg1, msg2);
    syscall_ioabortraw(1);
}

struct File *findEmptyFile() {
    struct File *ptr;
    for (ptr = s_files; ptr < s_files + (sizeof(s_files) / sizeof(s_files[0])); ptr++) {
        if (ptr->flags == 0) return ptr;
    }
    ioAbortWithMsg("out of file descriptors", "");
    return NULL;
}

const char *splitFilepathAndFindDevice(const char *name, struct Device **device, int *deviceId) {
    // The retail kernel finds a device by a name of up to 36 characters, digits
    // included. What does not fit is left out, and no device is found.
    char deviceName[37];
    char *dPtr;
    while (*name == ' ') name++;
    deviceName[0] = 0;

    for (dPtr = deviceName; *name != ':' && *name != 0; name++) {
        if (dPtr < (deviceName + sizeof(deviceName) - 1)) *dPtr++ = *name;
    }
    *dPtr = 0;

    int id = 0;
    if (*name) {
        name++;
        // The unit is the run of hexadecimal digits that ends the name,
        // letters included: "bu10" is unit 0x10 of "bu", "rec" is unit 0xec
        // of "r".
        while ((dPtr > deviceName) && isxdigit(dPtr[-1])) dPtr--;
        char *firstDigit = dPtr;
        char c;
        while ((c = *dPtr++)) {
            id = id * 0x10 + (isdigit(c) ? c - '0' : tolower(c) - 'a' + 10);
        }
        *firstDigit = 0;
    }
    *deviceId = id;
    if (!(*device = findDevice(deviceName))) return (char *)-1;
    return name;
}

__attribute__((section(".ramtext"))) void cdevscan() {
    for (int i = 0; i < sizeof(s_files) / sizeof(s_files[0]); i++) {
        if (s_files[i].flags & 0x1000) psxioctl(i, PSXFIOCSCAN, 0);
    }
}

/* The console input ring. Same semantics as the retail kernel: `start` is
   where the next byte is written and `end` where the next one is read, the
   ring holds at most 255 bytes, and a byte arriving into a full ring is
   dropped. */
void circputc(int c, struct CircularBuffer *circ) {
    uint8_t *put = circ->start;
    uint8_t *next = put + 1;
    if (next >= circ->buffer + sizeof(circ->buffer)) next = circ->buffer;
    if (next == circ->end) return;
    *put = c;
    circ->start = next;
}

int circgetc(struct CircularBuffer *circ) {
    if (circ->start == circ->end) ioAbortWithMsg("_circgetc", "");
    uint8_t c = *circ->end++;
    if (circ->end >= circ->buffer + sizeof(circ->buffer)) circ->end = circ->buffer;
    return c;
}

/* Out of raw mode, ^S stops the ring and ^Q restarts it (bit 7 ignored),
   neither being queued, and ^C aborts when break is enabled. A NUL byte is
   queued like any other. Input arriving while the ring is stopped is
   dropped. */
void cdevinput(struct CircularBuffer *circ, int c) {
    int8_t ch = c;
    if (ch && !(circ->flags & PSXCIRC_RAW)) {
        if ((ch == 3) && (circ->flags & PSXCIRC_BREAK)) ioabortraw(1);
        switch (ch & 0x7f) {
            case 0x13:
                circ->flags |= PSXCIRC_STOPPED;
                return;
            case 0x11:
                circ->flags &= ~PSXCIRC_STOPPED;
                return;
        }
    }
    if (circ->flags & PSXCIRC_STOPPED) return;
    circputc(ch, circ);
}

void psxexit(int code) {
    for (int i = 0; i < sizeof(s_files) / sizeof(s_files[0]); i++) psxclose(i);
    installStdIo(g_cachedInstallTTY);
    syscall__exit(code);
}

int isFileConsole(int fd) {
    struct File *file = getFileFromHandle(fd);
    if (file) return (file->device->flags & PSXDTTYPE_CONS) != 0;
    return 0;
}

int addDevice(struct Device *device) {
    struct Device *ptr = s_devices;

    while (1) {
        if (ptr >= (s_devices + sizeof(s_devices) / sizeof(s_devices[0]))) return 0;
        if (ptr->name == NULL) break;
        ptr++;
    }

    syscall_memcpy(ptr, device, sizeof(struct Device));
    syscall_flushCache();
    ptr->init();

    return 1;
}
