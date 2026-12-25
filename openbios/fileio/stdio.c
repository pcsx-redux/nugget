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

#include <stdarg.h>
#include <stdint.h>

#include "common/hardware/hwregs.h"
#include "common/psxlibc/ctype.h"
#include "common/psxlibc/ioctl.h"
#include "common/syscalls/syscalls.h"
#include "openbios/fileio/fileio.h"

static int s_currentTabulationColumn;
// not sure about this one
static int s_ignoreCarriageReturns;

void reopenStdio() {
    psxclose(0);
    psxclose(1);
    int r = psxopen("tty00:", PSXF_READ);
    if (r == 0) {
        psxopen("tty00:", PSXF_WRITE);
    }
}

void installStdIo(int installTTY) {
    POST = 3;
    s_currentTabulationColumn = 0;
    s_ignoreCarriageReturns = 0;
    removeDevice("tty");
    POST = 4;
    switch (installTTY) {
        case 0:
            syscall_addDummyConsoleDevice();
            break;
        case 1:
            syscall_addConsoleDevice();
            break;
        default:
            return;
    }
    POST = 5;
    reopenStdio();
    POST = 6;
}

int psxopen(const char* path, int mode) {
    struct File* file = findEmptyFile();

    const char* filename;
    int deviceId;
    struct Device* device;

    if (!file) {
        // technically, this isn't reachable, as ioabort isn't supposed
        // to return, but if someone overrides syscall_ioabort with
        // something else, then it could still happen.
        psxerrno = PSXEMFILE;
        return -1;
    }

    filename = splitFilepathAndFindDevice(path, &device, &deviceId);
    if (filename == ((char*)-1)) {
        psxerrno = PSXENODEV;
        // technically not needed, as the file never got effectively
        // opened, but doesn't really hurt at the end of the day.
        file->flags = 0;
        return -1;
    }

    file->flags = mode;
    file->deviceId = deviceId;
    file->device = device;
    file->deviceFlags = device->flags;
    if (device->open(file, filename, mode) != 0) {
        psxerrno = file->errno;
        file->flags = 0;
        return -1;
    }

    file->offset = 0;
    file->fd = file - getFileFromHandle(0);
    return file->fd;
}

int psxlseek(int fd, int offset, int whence) {
    struct File* file = getFileFromHandle(fd);
    if (!file || !file->flags) {
        psxerrno = PSXEBADF;
        return -1;
    }

    switch (whence) {
        case PSXSEEK_SET:
            file->offset = offset;
            break;
        case PSXSEEK_CUR:
            file->offset += offset;
            break;
        case PSXSEEK_END:
            // yes, this is actually what the retail bios does.
            break;
        default:
            romsyscall_printf("invalid lseek arg");
            file->errno = psxerrno = PSXEINVAL;
            return -1;
    }
    return file->offset;
}

int psxread(int fd, void* buffer, int size) {
    struct File* file = getFileFromHandle(fd);
    if (!file || !file->flags) {
        psxerrno = PSXEBADF;
        return -1;
    }

    cdevscan();

    int ret;

    if (file->deviceFlags & PSXDTTYPE_FS) {
        ret = file->device->read(file, buffer, size);
    } else {
        struct Device* device = file->device;
        file->buffer = buffer;
        file->count = size;
        if (device->flags & PSXDTTYPE_BLOCK) {
            int blockSize = device->blockSize;
            if (file->offset % blockSize) {
                romsyscall_printf("offset not on block boundary");
                return -1;
            }
            file->count /= blockSize;
        }
        ret = device->action(file, PSXREAD);
        if (ret > 0) file->offset += ret;
    }

    if (ret < 0) psxerrno = file->errno;

    return ret;
}

static __attribute__((noinline, long_call)) void reportOffset() { romsyscall_printf("offset not on block boundary"); }

// What runs for every character written to the console is in RAM. From the ROM
// one took 5000 cycles, where the retail kernel takes 600.
__attribute__((section(".ramtext"))) int psxwrite(int fd, void* buffer, int size) {
    struct File* file = getFileFromHandle(fd);
    if (!file || file->flags == 0) {
        psxerrno = PSXEBADF;
        return -1;
    }

    cdevscan();

    int ret;

    if (file->deviceFlags & PSXDTTYPE_FS) {
        ret = file->device->write(file, buffer, size);
    } else {
        struct Device* device = file->device;
        file->buffer = buffer;
        file->count = size;
        if (device->flags & PSXDTTYPE_BLOCK) {
            int blockSize = device->blockSize;
            if (file->offset % blockSize) {
                reportOffset();
                return -1;
            }
            file->count /= blockSize;
        }
        ret = device->action(file, PSXWRITE);
        if (ret > 0) file->offset += ret;
    }

    if (ret < 0) psxerrno = file->errno;

    return ret;
}

int psxclose(int fd) {
    struct File* file = getFileFromHandle(fd);
    if (!file || !file->flags) {
        psxerrno = PSXEBADF;
        return -1;
    }
    int ret = file->device->close(file);
    file->flags = 0;
    if (ret != 0) {
        psxerrno = file->errno;
        return -1;
    }
    return fd;
}

__attribute__((section(".ramtext"))) int psxioctl(int fd, int cmd, int arg) {
    struct File* file = getFileFromHandle(fd);
    uint32_t flags;
    if (!file || !(flags = file->flags)) {
        psxerrno = PSXEBADF;
        return -1;
    }

    if (cmd == PSXFIOCNBLOCK) {
        if (arg == 0) {
            file->flags = flags & ~4;
        } else {
            file->flags = flags | 4;
        }
        return 1;
    }

    if (file->device->ioctl(file, cmd, arg) < 0) {
        psxerrno = file->errno;
        return 0;
    }
    return 1;
}

int psxgetc(int fd) {
    char c;
    if (psxread(fd, &c, 1) < 1) return -1;
    return c;
}

int psxputc(int c, int fd) {
    char ch = c;
    return psxwrite(fd, &ch, 1);
}

__attribute__((section(".ramtext"))) void psxputchar(int c) {
    if (c == '\t') {
        do {
            psxputchar(' ');
        } while (s_currentTabulationColumn & 7);
    } else {
        char ch = c;
        if (ch == '\n') {
            psxputchar('\r');
            s_currentTabulationColumn = 0;
        } else if ((ch >= ' ') && (ch <= '~')) {
            // Control characters, the carriage return included, leave the
            // column where it is.
            s_currentTabulationColumn++;
        }
        psxwrite(1, &ch, 1);
    }
}

int psxgetchar() {
    char b;
    psxread(0, &b, 1);
    return b & 0x7f;
}

/* This most likely is trying to do an 'echo' console back to whatever this
   is reading from, as if it's reading one character at a time from a terminal.
   It's doing a lot of terminal shenanigans. Whatever this terminal is, it
   also has a special meanings for the values 0x13, 0x16, and 0x7f. Also,
   it's sort of assuming a maximum buffer length. It's wild. */
char* psxgets(char* const s) {
    char c;
    char* ptr = s;
    char* const end = s + 125;
    while (1) {
        c = psxgetchar();
        if (c == '\b' || c == 0x7f) {
            // On an empty line there is nothing to remove, and no bell either.
            if (ptr > s) {
                ptr--;
                // this tries to 'erase' the previously typed character
                // from the input terminal.
                psxputchar('\b');
                psxputchar(' ');
                psxputchar('\b');
            }
            continue;
        }
        if (c == '\t') c = ' ';  // replace tabs by spaces, with no tabulation control...
        if ((c == '\n') || (c == '\r')) {
            psxputchar('\n');
            *ptr = 0;
            break;  // sweet deliverance
        }
        if (c == 0x16) {
            c = psxgetchar();
            if (ptr < end) {
                *ptr++ = c;
                psxputchar(c);
            } else {
                psxputchar(7);  // meep
            }
            continue;
        }
        if (iscntrl(c) || (ptr >= end)) {
            psxputchar(7);  // meep
        } else {
            *ptr++ = c;
            psxputchar(c);
        }
    }
    return s;
}

__attribute__((section(".ramtext"))) void psxputs(const char* s) {
    if (!s) s = "<NULL>";
    char c;
    while ((c = *s++)) {
        psxputchar(c);
    }
}

static void repeat(char c, int count) {
    while (count-- > 0) syscall_putchar(c);
}

/* The retail printf, as measured. What sets it apart from the C one:
   - flags, width and precision can come in any order, the last one counts;
   - the sign and the 0x of a number are part of its precision;
   - %s and %c are padded with zeros too;
   - %hu, %hx and %ho extend the sign of the halfword, l wins over h, and
     D, U, O and p always take a whole word;
   - an unknown conversion prints its letter, without any padding, and one that
     the end of the string cuts short prints nothing;
   - the result and %n only count what the conversions printed, and not the text
     between them.
   psxprintf itself lives in printf.s */
int psxvprintf(const char* fmt, va_list ap) {
    int count = 0;
    while (1) {
        char c = *fmt++;
        if (c == 0) return count;
        if (c != '%') {
            syscall_putchar(c);
            continue;
        }

        char digits[12];
        char prefix[2];
        const char* text = digits;
        int prefixLength = 0, length = 0, zeros = 0;
        int width = 0, precision = -1;
        int left = 0, alternate = 0, isHalf = 0, isLong = 0;
        char pad = ' ', sign = 0;

    more:
        switch (c = *fmt++) {
            case 0:
                return count;
            case ' ':
                if (!sign) sign = ' ';
                goto more;
            case '+':
                sign = '+';
                goto more;
            case '-':
                left = 1;
                goto more;
            case '#':
                alternate = 1;
                goto more;
            case '0':
                pad = '0';
                goto more;
            case '1' ... '9':
                width = c - '0';
                while (isdigit(*fmt)) width = width * 10 + *fmt++ - '0';
                goto more;
            case '*':
                width = va_arg(ap, int);
                if (width < 0) {
                    left = 1;
                    width = (width == INT32_MIN) ? 0 : -width;
                }
                goto more;
            case '.':
                if (*fmt == '*') {
                    fmt++;
                    precision = va_arg(ap, int);
                } else {
                    precision = 0;
                    while (isdigit(*fmt)) precision = precision * 10 + *fmt++ - '0';
                }
                goto more;
            case 'h':
                isHalf = 1;
                goto more;
            case 'l':
                isLong = 1;
                goto more;
            case 'L':
                goto more;
            case 'n':
                if (isHalf && !isLong) {
                    *va_arg(ap, int16_t*) = count;
                } else {
                    *va_arg(ap, int*) = count;
                }
                continue;
            case 'c':
                digits[0] = va_arg(ap, int);
                length = 1;
                break;
            case 's':
                text = va_arg(ap, const char*);
                if (!text) text = "(null)";
                while ((length != precision) && text[length]) length++;
                break;
            case 'D':
            case 'U':
            case 'O':
            case 'p':
                isLong = 1;
                break;
            case 'd':
            case 'i':
            case 'u':
            case 'o':
            case 'x':
            case 'X':
                break;
            default:
                syscall_putchar(c);
                count++;
                continue;
        }

        if ((c != 'c') && (c != 's')) {
            uint32_t value = va_arg(ap, uint32_t);
            if (isHalf && !isLong) value = (int16_t)value;
            unsigned base = 10;
            char ten = 'a' - 10;
            switch (c) {
                case 'd':
                case 'i':
                case 'D':
                    if ((int32_t)value < 0) {
                        value = -value;
                        sign = '-';
                    }
                    if (sign) prefix[prefixLength++] = sign;
                    break;
                case 'o':
                case 'O':
                    base = 8;
                    break;
                case 'X':
                    ten = 'A' - 10;
                    // fall through
                case 'x':
                    if (alternate && value) {
                        prefix[prefixLength++] = '0';
                        prefix[prefixLength++] = c;
                    }
                    // fall through
                case 'p':
                    base = 16;
                    break;
            }
            char* first = digits + sizeof(digits);
            if (value || precision) {
                do {
                    unsigned digit = value % base;
                    *--first = digit + (digit < 10 ? '0' : ten);
                    value /= base;
                } while (value);
                if ((base == 8) && alternate && (*first != '0')) *--first = '0';
            }
            text = first;
            length = digits + sizeof(digits) - first;
            // Zeros up to the width are for numbers without a precision.
            if ((precision < 0) && (pad == '0') && !left) precision = width;
            pad = ' ';
            zeros = (precision < 0) ? 0 : precision - prefixLength - length;
            if (zeros < 0) zeros = 0;
        }

        int total = prefixLength + zeros + length;
        if (!left) repeat(pad, width - total);
        for (int i = 0; i < prefixLength; i++) syscall_putchar(prefix[i]);
        repeat('0', zeros);
        for (int i = 0; i < length; i++) syscall_putchar(text[i]);
        if (left) repeat(' ', width - total);
        count += (total < width) ? width : total;
    }
}

int psxrename(const char* oldName, const char* newName) {
    struct File* oldFile = findEmptyFile();
    if (!oldFile) {
        psxerrno = PSXEMFILE;
        return 0;
    }
    struct File* newFile = findEmptyFile();
    if (!newFile) {
        psxerrno = PSXEMFILE;
        oldFile->flags = 0;
        return 0;
    }
    struct Device* oldDevice;
    int oldDeviceId;
    const char* oldFilename = splitFilepathAndFindDevice(oldName, &oldDevice, &oldDeviceId);
    if (oldFilename == ((char*)-1)) {
        psxerrno = PSXENODEV;
        oldFile->flags = 0;
        newFile->flags = 0;
        return 0;
    }
    struct Device* newDevice;
    int newDeviceId;
    const char* newFilename = splitFilepathAndFindDevice(newName, &newDevice, &newDeviceId);
    if (newFilename == ((char*)-1)) {
        // The retail kernel compares the two devices without looking for a
        // missing second one.
        psxerrno = PSXEXDEV;
        oldFile->flags = 0;
        newFile->flags = 0;
        return 0;
    }
    // Only the device has to match, not its number: two card slots are the
    // same device, and the card driver uses the slot of the old name.
    if (oldDevice != newDevice) {
        psxerrno = PSXEXDEV;
        oldFile->flags = 0;
        newFile->flags = 0;
        return 0;
    }
    oldFile->deviceId = oldDeviceId;
    oldFile->device = oldDevice;
    newFile->deviceId = newDeviceId;
    newFile->device = newDevice;
    if (oldDevice->rename(oldFile, oldFilename, newFile, newFilename) != 0) {
        psxerrno = oldFile->errno;
        oldFile->flags = 0;
        newFile->flags = 0;
        return 0;
    }
    oldFile->flags = 0;
    newFile->flags = 0;
    return 1;
}

int psxerase(const char* path) {
    struct File* file = findEmptyFile();
    if (!file) {
        psxerrno = PSXEMFILE;
        return 0;
    }
    struct Device* device;
    int deviceId;
    const char* filename = splitFilepathAndFindDevice(path, &device, &deviceId);
    if (filename == ((char*)-1)) {
        psxerrno = PSXENODEV;
        file->flags = 0;
        return 0;
    }
    file->deviceId = deviceId;
    file->device = device;
    if (device->erase(file, filename) != 0) {
        psxerrno = file->errno;
        file->flags = 0;
        return 0;
    }
    file->flags = 0;
    return 1;
}
