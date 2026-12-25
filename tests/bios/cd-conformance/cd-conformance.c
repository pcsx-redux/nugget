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

#include "common/hardware/pcsxhw.h"
#include "common/kernel/openbios.h"
#include "common/psxlibc/direntry.h"
#include "common/syscalls/syscalls.h"
#include "openbios/charset/sjis.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

#define A0(i, ...) bioscall(0xa0, i, __VA_ARGS__, 0, 0, 0, 0)
#define B0(i, ...) bioscall(0xb0, i, __VA_ARGS__, 0, 0, 0, 0)

// The macros of cester evaluate their arguments twice, and most of the calls
// here change something.
#define checkEq(expected, value)                  \
    do {                                          \
        int value_ = (int)(value);                \
        cester_assert_int_eq((expected), value_); \
    } while (0)
#define checkAtLeast(value, least)             \
    do {                                       \
        int value_ = (int)(value);             \
        cester_assert_int_ge(value_, (least)); \
    } while (0)

// The kernel's CD-ROM calls and file system, exe loading, GetConf and the kanji
// lookup. Every value is what the retail kernel gives, except where a comment
// says otherwise.
//
// Without a disc, only the cases that need none check anything. With any disc,
// the answers are compared with what the program reads from the directories
// itself. The cases that need the disc of make-disc.lua recognize it by its
// volume name.

// clang-format off

CESTER_BODY(
uint32_t bioscall(uint32_t table, uint32_t index, ...);
int execChecked(void * header, int a, int b, uint32_t * out);
int openChecked(const char * name, uint32_t * out);
void execEntry(void);

uint32_t g_entered[5];

static uint32_t s_buffer[0x2000 / 4];
static uint32_t s_directory[0x800 / 4];
static uint32_t s_pathTable[0x800 / 4];
static uint32_t s_sectors;
static uint32_t s_header[24];
static int s_haveDisc;
static int s_ourDisc;
static int s_done;
static int s_error;

// SystemError never returns, unless a program replaces it.
static int s_systemErrors;
static uint32_t s_systemErrorType;
static uint32_t s_systemErrorCode;
static void onSystemError(uint32_t type, uint32_t code) {
    s_systemErrors++;
    s_systemErrorType = type;
    s_systemErrorCode = code;
}

static uint32_t s_readSector;
static int s_reads;
static int countReads(int count, void * buffer, uint32_t mode) {
    int ret = ((int (*)(int, void *, uint32_t)) s_readSector)(count, buffer, mode);
    if (ret) s_reads++;
    return ret;
}

static uint32_t load32(const uint8_t * p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (p[3] << 24); }
static int lastError(void) { return B0(0x54, 0); }
// The error number is only written by calls that fail.
static void clearError(void) { B0(0x36, 99); }
static int readSectors(int count, int sector, void * buffer) { return A0(0xa5, count, sector, buffer); }

static void setup(void) {
    volatile uint32_t * const a0table = (volatile uint32_t *) 0x200;
    a0table[0xa1] = (uint32_t) onSystemError;
    s_readSector = a0table[0x7e];
    a0table[0x7e] = (uint32_t) countReads;
    // With -loadexe the kernel never got to its CD-ROM setup. SetConf brings
    // the handlers and the events, and A(95h) the drive. A(71h) would add the
    // handlers a second time where they are present, and does not return on
    // some consoles without a disc.
    A0(0x9c, 0x10, 4, 0x801fff00);
    for (int i = 0; (i < 3) && !A0(0x95, 0); i++);
    s_haveDisc = readSectors(1, 16, s_buffer) == 1;
    const uint8_t * volume = (const uint8_t *) s_buffer;
    if (!s_haveDisc || (strncmp((const char *) volume + 1, "CD001", 5) != 0)) {
        s_haveDisc = 0;
        return;
    }
    s_ourDisc = strncmp((const char *) volume + 40, "CDCONF", 6) == 0;
    uint32_t pathTable = load32(volume + 140);
    uint32_t root = load32(volume + 158);
    s_sectors = load32(volume + 80);
    if ((readSectors(1, pathTable, s_pathTable) != 1) || (readSectors(1, root, s_directory) != 1)) s_haveDisc = 0;
    B0(0x40, "cdrom:\\");
}

// Record number `index` of the directory in s_directory, or NULL. The kernel
// knows 40 of them, "." being number 0.
static const uint8_t * getRecord(int index) {
    const uint8_t * p = (const uint8_t *) s_directory;
    if (index >= 40) return NULL;
    while ((p < (const uint8_t *) s_directory + 0x800) && *p) {
        if (index-- == 0) return p;
        p += *p;
    }
    return NULL;
}
static int findRecord(const char * name) {
    const uint8_t * record;
    int length = strlen(name);
    for (int i = 0; (record = getRecord(i)); i++) {
        if ((record[32] == length) && (memcmp(record + 33, name, length) == 0)) return i;
    }
    return -1;
}

static int sameAsRecord(const struct DirEntry * entry, const uint8_t * record) {
    int length = record[32];
    return (strlen(entry->name) == length) && (memcmp(entry->name, record + 33, length) == 0) &&
           (entry->attributes == 0) && (entry->size == load32(record + 10)) && (entry->LBA == load32(record + 2));
}

// Goes on with nextfile and compares with the records from `index` on whose
// name is no longer than `longest`. Returns how many matched, or -1.
static int compareRest(struct DirEntry * entry, int index, int longest) {
    int matched = 0;
    const uint8_t * record;
    while ((record = getRecord(index++))) {
        if (record[32] > longest) continue;
        if ((struct DirEntry *) B0(0x43, entry) != entry) return -1;
        if (!sameAsRecord(entry, record)) return -1;
        matched++;
    }
    return B0(0x43, entry) == 0 ? matched : -1;
}
// The same from firstfile2 on. The first record, ".", is never listed.
static int compareList(const char * pattern, int longest) {
    struct DirEntry entry;
    const uint8_t * record = NULL;
    int index = 1;
    memset(&entry, 0xa5, sizeof(entry));
    while ((record = getRecord(index++)) && (record[32] > longest));
    struct DirEntry * first = (struct DirEntry *) B0(0x42, pattern, &entry);
    if (!record) return first ? -1 : 0;
    if ((first != &entry) || !sameAsRecord(&entry, record)) return -1;
    int rest = compareRest(&entry, index, longest);
    return rest < 0 ? rest : rest + 1;
}
static int countList(const char * pattern) {
    struct DirEntry entry;
    int count = 0;
    struct DirEntry * found = (struct DirEntry *) B0(0x42, pattern, &entry);
    while (found) {
        count++;
        found = (struct DirEntry *) B0(0x43, &entry);
    }
    return count;
}

// Opens and closes. Returns 0, or the error number.
static int tryOpen(const char * name) {
    clearError();
    int fd = B0(0x32, name, 1);
    if (fd < 0) return lastError();
    B0(0x36, fd);
    return 0;
}
// The first sector number of a file, from the file's control block.
static int openLBA(const char * name) {
    int fd = B0(0x32, name, 1);
    if (fd < 0) return -1;
    int lba = *(uint32_t *) (*(uint32_t *) 0x140 + fd * 0x2c + 0x24);
    B0(0x36, fd);
    return lba;
}

// The first directory of the root that holds a file, from the path table. Its
// records replace the root's in s_directory.
static char s_directoryName[40];
static char s_fileName[40];
static int s_fileLBA;
static int enterSubdirectory(void) {
    int number = 1;
    for (const uint8_t * p = (const uint8_t *) s_pathTable; (p < (const uint8_t *) s_pathTable + 0x800) && *p;
         p += 8 + *p + (*p & 1), number++) {
        if ((number == 1) || (number > 44) || (p[6] != 1) || p[7] || (*p > 8)) continue;
        if (readSectors(1, load32(p + 2), s_directory) != 1) return 0;
        const uint8_t * record;
        for (int i = 2; (record = getRecord(i)); i++) {
            if ((record[25] & 2) || (record[32] > 14)) continue;
            memcpy(s_directoryName, p + 8, *p);
            s_directoryName[*p] = 0;
            memcpy(s_fileName, record + 33, record[32]);
            s_fileName[record[32]] = 0;
            s_fileLBA = load32(record + 2);
            return 1;
        }
    }
    return 0;
}
static void enterRoot(void) {
    readSectors(1, 16, s_buffer);
    readSectors(1, load32((const uint8_t *) s_buffer + 158), s_directory);
}
static char s_path[80];
static const char * makePath(const char * a, const char * b, const char * c) {
    strcpy(s_path, a);
    strcat(s_path, b);
    strcat(s_path, c);
    return s_path;
}

// The events for the CD-ROM in the kernel's table of them.
static int countCDEvents(void) {
    const uint32_t * event = *(const uint32_t **) 0x120;
    int count = 0;
    for (uint32_t i = 0; i < *(uint32_t *) 0x124 / 0x1c; i++, event += 7) {
        if ((event[0] == 0xf0000003) && event[1]) count++;
    }
    return count;
}

static void fillBuffer(void) { memset(s_buffer, 0xa5, sizeof(s_buffer)); }
// How much of the buffer was written.
static int writtenBytes(void) {
    int size = sizeof(s_buffer);
    while (size && (((const uint8_t *) s_buffer)[size - 1] == 0xa5)) size--;
    return size;
}

// A pass is about 20 cycles in the emulator, the only place this runs in.
static void delayMs(int ms) {
    for (volatile int i = 0; i < ms * 1700; i++);
}

static uint32_t s_events[3];
static void openEvents(void) {
    static const uint32_t specs[3] = {0x20, 0x80, 0x8000};
    for (int i = 0; i < 3; i++) {
        s_events[i] = B0(0x08, 0xf0000003, specs[i], 0x2000, 0);
        B0(0x0c, s_events[i]);
        B0(0x0b, s_events[i]);
    }
}
static void closeEvents(void) {
    for (int i = 0; i < 3; i++) B0(0x09, s_events[i]);
}
static uint32_t pollEvents(int passes) {
    for (int i = 0; i < passes; i++) {
        if (B0(0x0b, s_events[0])) return 0x20;
        if (B0(0x0b, s_events[1])) return 0x80;
        if (B0(0x0b, s_events[2])) return 0x8000;
    }
    return 0;
}

static uint32_t waitForEvent(void) { return pollEvents(300000); }

static void makeHeader(uint32_t stack, uint32_t stackOffset, uint32_t bss, uint32_t bssSize) {
    memset(s_header, 0xa5, sizeof(s_header));
    s_header[0] = (uint32_t) execEntry;
    s_header[1] = 0x12345678;
    s_header[6] = bss;
    s_header[7] = bssSize;
    s_header[8] = stack;
    s_header[9] = stackOffset;
}
)

CESTER_BEFORE_ALL(test_instance,
    if (!s_done) {
        s_done = 1;
        setup();
        ramsyscall_printf("disc: %s\n", s_ourDisc ? "make-disc.lua" : s_haveDisc ? "yes" : "none");
    }
)

CESTER_TEST(load_from_an_unknown_device, test_instance,
    memset(s_header, 0xa5, sizeof(s_header));
    checkEq(0, A0(0x41, "zz:X", s_header));
    checkEq(0, A0(0x42, "zz:X", s_header));
    for (int i = 0; i < 24; i++) cester_assert_uint_eq(0xa5a5a5a5, s_header[i]);
)

CESTER_TEST(exec_without_a_stack, test_instance,
    uint32_t out[5];
    makeHeader(0, 0x100, 0, 0);
    checkEq(1, execChecked(s_header, 5, 6, out));
    cester_assert_uint_eq(5, g_entered[0]);
    cester_assert_uint_eq(6, g_entered[1]);
    cester_assert_uint_eq(0x12345678, g_entered[2]);
    cester_assert_uint_eq(out[0], g_entered[3]);
    cester_assert_uint_eq(0x22220000, g_entered[4]);
    // The caller's registers are kept in the header.
    cester_assert_uint_eq(out[0], s_header[10]);
    cester_assert_uint_eq(0x22220000, s_header[11]);
    cester_assert_uint_eq(0x33330000, s_header[12]);
    cester_assert_uint_eq(0x11110000, s_header[14]);
    cester_assert_uint_eq(0xa5a5a5a5, s_header[15]);
)

CESTER_TEST(exec_with_a_stack, test_instance,
    uint32_t out[5];
    static uint32_t stack[128];
    makeHeader((uint32_t) stack, 0x100, 0, 0);
    checkEq(1, execChecked(s_header, 5, 6, out));
    cester_assert_uint_eq((uint32_t) stack + 0x100, g_entered[3]);
    cester_assert_uint_eq((uint32_t) stack + 0x100, g_entered[4]);
    cester_assert_uint_eq(out[0], out[1]);
    cester_assert_uint_eq(0x22220000, out[2]);
    cester_assert_uint_eq(0x33330000, out[3]);
    cester_assert_uint_eq(0x11110000, out[4]);
)

CESTER_TEST(exec_clears_whole_words, test_instance,
    static uint32_t bss[4];
    uint32_t out[5];
    for (int size = 0; size <= 12; size++) {
        for (int i = 0; i < 4; i++) bss[i] = 0xa5a5a5a5;
        makeHeader(0, 0, (uint32_t) bss, size);
        execChecked(s_header, 0, 0, out);
        for (int i = 0; i < 4; i++) cester_assert_uint_eq(i * 4 < size ? 0 : 0xa5a5a5a5, bss[i]);
    }
)

// Spec Ops: Airborne Commando reads the address of the three values out of the
// first two instructions of GetConf, and writes them there.
CESTER_TEST(get_conf_opcodes_locate_the_values, test_instance,
    const uint16_t * code = *(const uint16_t * const *) 0x474;
    int events = 0;
    int threads = 0;
    uint32_t stack = 0;
    A0(0x9d, &events, &threads, &stack);
    checkEq(0x10, events);
    checkEq(4, threads);
    cester_assert_uint_eq(0x801fff00, stack);
    const uint32_t * values = (const uint32_t *) (((uint32_t) code[0] << 16) - 8 + (int16_t) code[2]);
    cester_assert_uint_eq(threads, values[0]);
    cester_assert_uint_eq(events, values[1]);
    cester_assert_uint_eq(stack, values[2]);
)

// JIS level 1 in Shift-JIS: 2965 kanji without a gap, from 889Fh to 9872h. The
// second byte goes from 40h to FCh and skips 7Fh.
CESTER_TEST(kanji_are_numbered_without_a_gap, test_instance,
    uint32_t base = B0(0x51, 0x889f);
    int number = 0;
    int wrong = 0;
    int wrongGlyphs = 0;
    int wrongInCarts = 0;
    for (int hi = 0x88; hi <= 0x98; hi++) {
        for (int lo = 0x40; lo <= 0xfc; lo++) {
            int code = (hi << 8) | lo;
            if ((lo == 0x7f) || (code < 0x889f) || (code > 0x9872)) continue;
            if (B0(0x53, code) != number) wrong++;
            if (B0(0x51, code) != (base + number * 30)) wrongGlyphs++;
            if (Krom2Offset(code) != number) wrongInCarts++;
            number++;
        }
    }
    checkEq(2965, number);
    checkEq(0, wrong);
    checkEq(0, wrongGlyphs);
    checkEq(0, wrongInCarts);
)

CESTER_TEST(async_read_of_nothing, test_instance,
    openEvents();
    checkEq(0, A0(0x7e, 0, s_buffer, 0x80));
    checkEq(0, A0(0x7e, -1, s_buffer, 0x80));
    checkEq(0, pollEvents(10000));
    closeEvents();
)

CESTER_TEST(async_one_command_at_a_time, test_instance,
    static uint8_t msf[3] = {0x00, 0x02, 0x16};
    static uint8_t first;
    static uint8_t second;
    first = second = 0xee;
    openEvents();
    int started = A0(0x7c, &first);
    int again = A0(0x7c, &second);
    int mode = A0(0x81, 0x80);
    int seek = A0(0x78, msf);
    int read = A0(0x7e, 1, s_buffer, 0x80);
    checkEq(0x20, waitForEvent());
    checkEq(1, started);
    checkEq(0, again);
    checkEq(0, mode);
    checkEq(0, seek);
    checkEq(0, read);
    cester_assert_uint_ne(0xee, first);
    cester_assert_uint_eq(0xee, second);
    checkEq(1, A0(0x81, 0x80));
    checkEq(0x20, waitForEvent());
    closeEvents();
)

CESTER_TEST(irq_auto_abort_returns_the_old_flag, test_instance,
    int wasEnabled = enterCriticalSection();
    int a = A0(0x9e, 0, 0);
    int b = A0(0x9e, 0, 1);
    int c = A0(0x9e, 1, 0);
    int d = A0(0x9e, 1, 1);
    if (wasEnabled) leaveCriticalSection();
    checkEq(1, a);
    checkEq(0, b);
    checkEq(1, c);
    checkEq(0, d);
)

CESTER_TEST(without_a_disc, test_instance,
    if (s_haveDisc) return;
    struct DirEntry entry;
    clearError();
    checkEq(-1, readSectors(1, 16, s_buffer));
    checkEq(-1, B0(0x32, "cdrom:NOFILE.X;1", 1));
    // cd returns 0 for success. Neither of the two reports an error number.
    clearError();
    checkEq(1, B0(0x40, "cdrom:\\"));
    checkEq(0, B0(0x42, "cdrom:*", &entry));
    checkEq(PSXEBADF, lastError());
)

CESTER_TEST(read_sectors, test_instance,
    if (!s_haveDisc) return;
    fillBuffer();
    checkEq(3, readSectors(3, 16, s_buffer));
    checkEq(0, strncmp((const char *) s_buffer + 1, "CD001", 5));
    cester_assert_uint_eq(0xa5a5a5a5, s_buffer[0x1800 / 4]);
    s_systemErrors = 0;
    checkEq(-1, readSectors(0, 16, s_buffer));
    checkEq(1, s_systemErrors);
    cester_assert_uint_eq(0x44, s_systemErrorType);
    cester_assert_uint_eq(0x0c, s_systemErrorCode);
)

CESTER_TEST(async_sector_sizes, test_instance,
    if (!s_haveDisc) return;
    static const uint16_t modes[4] = {0x80, 0x180, 0x90, 0xa0};
    static const uint16_t sizes[4] = {0x800, 0x800, 0x918, 0x924};
    static uint8_t msf[3] = {0x00, 0x02, 0x16};
    openEvents();
    for (int i = 0; i < 4; i++) {
        checkEq(1, A0(0x78, msf));
        checkEq(0x20, waitForEvent());
        fillBuffer();
        checkEq(1, A0(0x7e, 1, s_buffer, modes[i]));
        int again = A0(0x7e, 1, s_buffer, modes[i]);
        int mode = A0(0x81, 0x80);
        checkEq(0x20, waitForEvent());
        checkEq(0, again);
        checkEq(0, mode);
        // The end of a whole sector is its checksums, which can be A5h.
        if (i < 2) {
            cester_assert_uint_eq(0xa5a5a5a5, s_buffer[sizes[i] / 4]);
        } else {
            checkEq(sizes[i], writtenBytes());
        }
    }
    A0(0x81, 0x80);
    waitForEvent();
    closeEvents();
)

CESTER_TEST(open_names, test_instance,
    int number = s_haveDisc ? findRecord("SYSTEM.CNF;1") : -1;
    if (number < 0) return;
    int lba = load32(getRecord(number) + 2);
    checkEq(lba, openLBA("cdrom:SYSTEM.CNF;1"));
    checkEq(lba, openLBA("cdrom:\\SYSTEM.CNF;1"));
    checkEq(lba, openLBA("cdrom:\\\\SYSTEM.CNF;1"));
    checkEq(lba, openLBA("cdrom:system.cnf;1"));
    checkEq(lba, openLBA("cdrom:SYSTEM.CNF"));
    checkEq(lba, openLBA("cdrom:SYSTEM.CNF;1?"));
    checkEq(lba, openLBA("cdrom0:SYSTEM.CNF;1"));
    checkEq(lba, openLBA("cdrom7:SYSTEM.CNF;1"));
    checkEq(load32(getRecord(1) + 2), openLBA("cdrom:?????????????"));
    checkEq(PSXENOENT, tryOpen("cdrom:SYSTEM.CNF;2"));
    checkEq(PSXENOENT, tryOpen("cdrom:SYSTEM.CNF;"));
    checkEq(PSXENOENT, tryOpen("cdrom:SYS*"));
    checkEq(PSXENOENT, tryOpen("cdrom:NOFILE.X;1"));
    checkEq(PSXENOENT, tryOpen("cdrom:"));
    checkEq(PSXENOENT, tryOpen("cdrom:\\"));
)

// CdGetLbn takes a path without a device. It adds no version and makes no
// capitals. A path that names nothing gives 0, and so does the root.
// The first record of a directory gives -1.
CESTER_TEST(first_sector_of_a_file, test_instance,
    int number = s_haveDisc ? findRecord("SYSTEM.CNF;1") : -1;
    if (number < 0) return;
    int lba = load32(getRecord(number) + 2);
    B0(0x40, "cdrom:\\");
    checkEq(lba, A0(0xa4, "\\SYSTEM.CNF;1"));
    checkEq(lba, A0(0xa4, "SYSTEM.CNF;1"));
    checkEq(0, A0(0xa4, "\\system.cnf;1"));
    checkEq(0, A0(0xa4, "\\SYSTEM.CNF"));
    checkEq(0, A0(0xa4, "cdrom:\\SYSTEM.CNF;1"));
    checkEq(0, A0(0xa4, "\\NOFILE.X;1"));
    checkEq(0, A0(0xa4, "\\"));
    checkEq(0, A0(0xa4, ""));
    checkEq(-1, A0(0xa4, "\\?"));
    // nextfile goes on from there, like after open.
    struct DirEntry entry;
    B0(0x42, "cdrom:*", &entry);
    A0(0xa4, "\\SYSTEM.CNF;1");
    checkAtLeast(compareRest(&entry, number + 1, 20), 0);
    if (!s_ourDisc) return;
    checkEq(openLBA("cdrom:\\DATABASE\\FILE.DAT;1"), A0(0xa4, "\\DATABASE\\FILE.DAT;1"));
    checkEq(0, A0(0xa4, "\\NODIR\\FILE.DAT;1"));
    checkEq(0, A0(0xa4, "\\NODIR\\"));
    checkEq(-1, A0(0xa4, "\\DATABASE\\"));
    checkEq(load32(getRecord(findRecord("DATABASE")) + 2), A0(0xa4, "\\DATABASE"));
    checkEq(0, B0(0x40, "cdrom:\\DATABASE"));
    checkEq(openLBA("cdrom:\\DATABASE\\FILE.DAT;1"), A0(0xa4, "FILE.DAT;1"));
    checkEq(0, A0(0xa4, "SYSTEM.CNF;1"));
    checkEq(-1, A0(0xa4, ""));
    checkEq(0, A0(0xa4, "\\"));
    B0(0x40, "cdrom:\\");
)

// CdGetStatus: the motor is on and the lid closed.
CESTER_TEST(get_status, test_instance,
    if (!s_haveDisc) return;
    readSectors(1, 16, s_buffer);
    checkEq(2, A0(0xa6, 0) & 0x12);
)

// The functions of the device, called with a file block of the program's.
CESTER_TEST(device_functions, test_instance,
    int number = s_haveDisc ? findRecord("SYSTEM.CNF;1") : -1;
    if (number < 0) return;
    static struct File file;
    struct DirEntry entry;
    memset(&file, 0, sizeof(file));
    checkEq(0, A0(0x5f, &file, "system.cnf", 1));
    cester_assert_uint_eq(load32(getRecord(number) + 2), file.LBA);
    cester_assert_uint_eq(load32(getRecord(number) + 10), file.length);
    if (file.length <= 0x800) {
        checkEq(file.length, A0(0x60, &file, s_buffer, 0x800));
        checkEq(-1, A0(0x60, &file, s_buffer, 0x800));
        cester_assert_uint_eq(PSXEINVAL, file.errno);
    }
    checkEq(-1, A0(0x5f, &file, "nofile", 1));
    cester_assert_uint_eq(PSXENOENT, file.errno);
    checkEq((int) &entry, A0(0x62, &file, "*", &entry));
    checkEq(1, sameAsRecord(&entry, getRecord(1)));
    checkAtLeast(compareRest(&entry, 2, 20), 0);
    checkEq(0, A0(0x63, &file, &entry));
    checkEq(1, A0(0x64, &file, "\\"));
    checkEq(0, A0(0x62, &file, "NOFILE", &entry));
)

// _96_remove closes the five events, takes the handlers out, and leaves the
// interrupts off. _96_init brings the events and the handlers back.
CESTER_TEST(remove_and_init, test_instance,
    if (!s_haveDisc) return;
    int before = countCDEvents();
    A0(0x72, 0);
    int offAfterRemove = !enterCriticalSection();
    leaveCriticalSection();
    int removed = countCDEvents();
    int dequeued = A0(0xa3, 0);
    A0(0x71, 0);
    int offAfterInit = !enterCriticalSection();
    leaveCriticalSection();
    checkEq(5, before);
    checkEq(1, offAfterRemove);
    checkEq(0, removed);
    checkEq(0, offAfterInit);
    checkEq(5, countCDEvents());
    checkEq(0, dequeued);
    checkEq(1, readSectors(1, 16, s_buffer));
    checkEq(0, B0(0x40, "cdrom:\\"));
)

CESTER_TEST(read_a_file, test_instance,
    int number = s_haveDisc ? findRecord("SYSTEM.CNF;1") : -1;
    if (number < 0) return;
    int size = load32(getRecord(number) + 10);
    // Bigger than this nobody writes one, but the cases below want one sector.
    if (size > 0x800) return;
    int fd = B0(0x32, "cdrom:SYSTEM.CNF;1", 1);
    checkAtLeast(fd, 0);
    fillBuffer();
    s_reads = 0;
    checkEq(size, B0(0x34, fd, s_buffer, 0x800));
    // Nothing but the file is read from the disc.
    checkEq(1, s_reads);
    cester_assert_uint_eq(0xa5a5a5a5, s_buffer[0x800 / 4]);
    checkEq(size, B0(0x33, fd, 0, 1));
    clearError();
    checkEq(-1, B0(0x34, fd, s_buffer, 0x800));
    checkEq(PSXEINVAL, lastError());
    B0(0x33, fd, 0, 0);
    clearError();
    checkEq(-1, B0(0x34, fd, s_buffer, 0x400));
    checkEq(PSXEINVAL, lastError());
    B0(0x33, fd, 0x80, 0);
    clearError();
    checkEq(-1, B0(0x34, fd, s_buffer, 0x800));
    checkEq(PSXEINVAL, lastError());
    B0(0x33, fd, 0, 0);
    checkEq(size, B0(0x34, fd, s_buffer, 0x1000));
    checkEq(0, B0(0x35, fd, s_buffer, 0x800));
    clearError();
    checkEq(-1, B0(0x3a, fd));
    checkEq(PSXEINVAL, lastError());
    checkEq(fd, B0(0x36, fd));
)

// The retail kernel gives the same answer after a SystemError(44h,0Ch), so only
// to programs that replaced SystemError.
CESTER_TEST(read_no_bytes, test_instance,
    int number = s_haveDisc ? findRecord("SYSTEM.CNF;1") : -1;
    if (number < 0) return;
    int fd = B0(0x32, "cdrom:SYSTEM.CNF;1", 1);
    s_systemErrors = 0;
    clearError();
    checkEq(-1, B0(0x34, fd, s_buffer, 0));
    checkEq(PSXEBUSY, lastError());
    checkEq(0, B0(0x33, fd, 0, 1));
    if (isOpenBiosPresent()) checkEq(0, s_systemErrors);
    B0(0x36, fd);
)

CESTER_TEST(list_the_root, test_instance,
    if (!s_haveDisc) return;
    int count = 0;
    while (getRecord(count)) count++;
    checkEq(count - 1, compareList("cdrom:*", 20));
    checkEq(count - 1, compareList("cdrom:", 20));
    checkEq(count - 1, compareList("cdrom:\\*", 19));
    checkEq(count - 1, compareList("cdrom:????????????????????", 20));
    static char wildcards[] = "cdrom:????????????????????????????????????????????????????????????";
    checkEq(count - 1, compareList(wildcards, 60));
    wildcards[6 + 44] = 0;
    checkEq(count - 1, compareList(wildcards, 44));
    // What follows the "*" does not count.
    checkEq(count - 1, compareList("cdrom:*.ZZZ", 20));
    // A "?" matches the end of a name too.
    checkAtLeast(compareList("cdrom:????????", 8), 0);
    checkEq(0, countList("cdrom:\\"));
    checkEq(0, countList("cdrom:NOFILE"));
)

CESTER_TEST(list_one_file, test_instance,
    int number = s_haveDisc ? findRecord("SYSTEM.CNF;1") : -1;
    if (number < 0) return;
    checkEq(1, countList("cdrom:SYSTEM.CNF;1"));
    checkEq(1, countList("cdrom:system.cnf;1"));
    checkEq(1, countList("cdrom:SYSTEM.CNF*"));
    checkEq(1, countList("cdrom:SYSTEM.CNF;1*"));
    // Unlike open, firstfile2 does not add the version.
    checkEq(0, countList("cdrom:SYSTEM.CNF"));
    checkEq(0, countList("cdrom:SYSTEM.CNF?"));
)

// open and firstfile2 share the number of the record they found.
CESTER_TEST(nextfile_continues_from_an_opened_file, test_instance,
    int number = s_haveDisc ? findRecord("SYSTEM.CNF;1") : -1;
    if (number < 0) return;
    struct DirEntry entry;
    B0(0x42, "cdrom:*", &entry);
    checkEq(0, tryOpen("cdrom:SYSTEM.CNF;1"));
    checkAtLeast(compareRest(&entry, number + 1, 20), 0);
    // Reading the file changes nothing.
    B0(0x42, "cdrom:*", &entry);
    int fd = B0(0x32, "cdrom:SYSTEM.CNF;1", 1);
    checkAtLeast(B0(0x34, fd, s_buffer, 0x800), 1);
    B0(0x36, fd);
    checkAtLeast(compareRest(&entry, number + 1, 20), 0);
    // Nor does a file that is not there, nor CdReadSector.
    B0(0x42, "cdrom:*", &entry);
    checkEq(PSXENOENT, tryOpen("cdrom:NOFILE.X;1"));
    readSectors(1, 16, s_buffer);
    checkAtLeast(compareRest(&entry, 2, 20), 0);
    // cd ends the search.
    B0(0x42, "cdrom:*", &entry);
    B0(0x40, "cdrom:\\");
    checkEq(0, B0(0x43, &entry));
)

CESTER_TEST(subdirectories, test_instance,
    if (!s_haveDisc) return;
    if (enterSubdirectory()) {
        // "*" extends the whole path to 20 characters, no further.
        int left = 20 - 2 - strlen(s_directoryName);
        checkAtLeast(compareList(makePath("cdrom:\\", s_directoryName, "\\*"), left), 0);
        // Without it there is no such limit.
        checkAtLeast(compareList(makePath("cdrom:\\", s_directoryName, "\\????????????????"), 16), 0);
        checkEq(0, countList(makePath("cdrom:\\", s_directoryName, "\\")));
        checkEq(1, countList(makePath("cdrom:\\", s_directoryName, "")));
        checkEq(PSXENOENT, tryOpen(makePath("cdrom:\\", s_directoryName, "")));

        strcat(s_directoryName, "\\");
        checkEq(s_fileLBA, openLBA(makePath("cdrom:\\", s_directoryName, s_fileName)));
        // Names of directories take no "?".
        s_path[7] = '?';
        checkEq(PSXENOENT, tryOpen(s_path));
        s_directoryName[strlen(s_directoryName) - 1] = 0;

        checkEq(0, B0(0x40, makePath("cdrom:\\", s_directoryName, "")));
        checkAtLeast(compareList("cdrom:*", 20), 0);
        checkEq(s_fileLBA, openLBA(makePath("cdrom:", s_fileName, "")));
        for (char * p = s_directoryName; *p; p++) if ((*p >= 'A') && (*p <= 'Z')) *p += 0x20;
        checkEq(0, B0(0x40, makePath("cdrom:\\", s_directoryName, "")));
        checkEq(s_fileLBA, openLBA(makePath("cdrom:", s_fileName, "")));
        // These two name nothing, which cd does not notice.
        checkEq(0, B0(0x40, makePath("cdrom:", s_directoryName, "")));
        checkEq(PSXENOENT, tryOpen(makePath("cdrom:", s_fileName, "")));
        checkEq(0, B0(0x40, makePath("cdrom:\\", s_directoryName, "\\")));
        checkEq(PSXENOENT, tryOpen(makePath("cdrom:", s_fileName, "")));
    }
    enterRoot();
    checkEq(0, B0(0x40, "cdrom:\\NODIR"));
    checkEq(PSXENOENT, tryOpen("cdrom:SYSTEM.CNF;1"));
    s_reads = 0;
    checkEq(0, B0(0x40, "cdrom:\\"));
    // The volume descriptor and the path table, every time.
    checkEq(2, s_reads);
)

CESTER_TEST(load_a_short_file, test_instance,
    int number = s_haveDisc ? findRecord("SYSTEM.CNF;1") : -1;
    if ((number < 0) || (load32(getRecord(number) + 10) >= 0x800)) return;
    memset(s_header, 0xa5, sizeof(s_header));
    checkEq(0, A0(0x41, "cdrom:SYSTEM.CNF;1", s_header));
    cester_assert_uint_eq(0xa5a5a5a5, s_header[0]);
)

// From here on, the disc of make-disc.lua.

CESTER_TEST(forty_records_and_forty_four_directories, test_instance,
    if (!s_ourDisc) return;
    checkEq(0, tryOpen("cdrom:REC39.DAT;1"));
    checkEq(0, tryOpen("cdrom:REC40.DAT;1"));
    checkEq(PSXENOENT, tryOpen("cdrom:REC41.DAT;1"));
    checkEq(0, tryOpen("cdrom:\\N\\O\\P\\DIR43\\F.DAT;1"));
    checkEq(0, tryOpen("cdrom:\\N\\O\\P\\DIR44\\F.DAT;1"));
    checkEq(PSXENOENT, tryOpen("cdrom:\\N\\O\\P\\DIR45\\F.DAT;1"));
    checkEq(PSXENOENT, tryOpen("cdrom:\\N\\O\\P\\DIR46\\F.DAT;1"));
)

CESTER_TEST(names_in_nested_directories, test_instance,
    if (!s_ourDisc) return;
    // "\DATABASE\" leaves 10 characters to the "*", "\DATABASE\STAGE\" leaves 4.
    // The first entry is always the parent directory.
    checkEq(3, countList("cdrom:\\DATABASE\\*"));
    checkEq(1, countList("cdrom:\\DATABASE\\STAGE\\*"));
    checkEq(3, countList("cdrom:\\DATABASE\\STAGE\\????????????????"));
    checkEq(1, countList("cdrom:\\DATABASE\\LONGNAME.DAT;1"));
    checkEq(1, countList("cdrom:\\DATABASE\\STAGE\\LONGNAME.DAT;1"));
    checkEq(1, countList("cdrom:\\DATABASE\\STAGE\\A.B;1"));
    checkEq(0, tryOpen("cdrom:\\DATABASE\\STAGE\\LONGNAME.DAT"));
)

// The last of 40 records has a name of 31 characters. The retail kernel copies
// it over the path table, and does not find the last file.
CESTER_TEST(a_long_name_in_the_last_record, test_instance,
    if (!s_ourDisc || !isOpenBiosPresent()) return;
    checkEq(0, tryOpen("cdrom:SYSTEM.CNF;1"));
    checkEq(0, tryOpen("cdrom:\\EXE\\EXE39.DAT;1"));
    checkEq(PSXENOENT, tryOpen("cdrom:\\EXE\\EXE40.DAT;1"));
    checkEq(0, tryOpen("cdrom:SYSTEM.CNF;1"));
    // Loads the path table again, whatever happened to it.
    B0(0x40, "cdrom:\\");
)

CESTER_TEST(load_and_exec, test_instance,
    if (!s_ourDisc) return;
    uint32_t * const target = (uint32_t *) 0x801a0000;
    memset(s_header, 0xa5, sizeof(s_header));
    checkEq(1, A0(0x41, "cdrom:CHILD.EXE;1", s_header));
    cester_assert_uint_eq(0x801a0000, s_header[0]);
    cester_assert_uint_eq(0x12345678, s_header[1]);
    cester_assert_uint_eq(0x800, s_header[3]);
    cester_assert_uint_eq(0x801ffff0, s_header[8]);
    cester_assert_uint_eq(0, s_header[14]);
    cester_assert_uint_eq(0xa5a5a5a5, s_header[15]);
    // A size that is not whole sectors loads nothing, and is no error.
    memset(target, 0x5a, 0xc00);
    checkEq(1, A0(0x42, "cdrom:SHORT.EXE;1", s_header));
    cester_assert_uint_eq(0x12c, s_header[3]);
    cester_assert_uint_eq(0x5a5a5a5a, target[0]);
    int loaded = A0(0x42, "cdrom:CHILD.EXE;1", s_header);
    checkEq(1, loaded);
    if (!loaded) return;
    cester_assert_uint_eq(0xa5a5a5a5, target[0x1ff]);
    cester_assert_uint_eq(0x5a5a5a5a, target[0x200]);
    checkEq(1, A0(0x43, s_header, 1, 0));
    cester_assert_uint_eq(1, target[0x40]);
    cester_assert_uint_eq(0, target[0x41]);
    cester_assert_uint_eq(0x801ffff0, target[0x42]);
    cester_assert_uint_eq(0x12345678, target[0x43]);
)

// The retail kernel has no bound here either: it takes 56 characters, and
// crashes with 60.
CESTER_TEST(open_long_paths, test_instance,
    if (!s_haveDisc) return;
    static const char full[] = "cdrom:\\AAAAAAAA\\BBBBBBBB\\CCCCCCCC\\DDDDDDDD.EEE;1ZZZZZZZZZZZZZZZZZZ";
    static char name[80];
    uint32_t regs[8];
    for (int length = 30; length <= 56; length++) {
        memcpy(name, full, 6 + length);
        name[6 + length] = 0;
        clearError();
        int fd = openChecked(name, regs);
        for (int i = 0; i < 8; i++) cester_assert_uint_eq(i + 1, regs[i]);
        // Without its version, and with it.
        if (s_ourDisc && ((length == 40) || (length == 42))) {
            checkAtLeast(fd, 0);
        } else {
            checkEq(-1, fd);
            checkEq(PSXENOENT, lastError());
        }
        if (fd >= 0) B0(0x36, fd);
    }
)

// 127 characters are a path, version included. A "?" behind the end of a name
// matches, which makes a path of any length for a file that is there.
CESTER_TEST(open_the_longest_paths, test_instance,
    if (!s_haveDisc || (findRecord("SYSTEM.CNF;1") < 0) || !isOpenBiosPresent()) return;
    static char name[6 + 140];
    for (int withVersion = 0; withVersion < 2; withVersion++) {
        const char * const file = withVersion ? "cdrom:\\SYSTEM.CNF;1" : "cdrom:\\SYSTEM.CNF";
        // Without a version, open adds two characters.
        int longest = withVersion ? 127 : 125;
        for (int length = 120; length <= 130; length++) {
            memset(name, '?', sizeof(name));
            memcpy(name, file, strlen(file));
            name[6 + length] = 0;
            checkEq(length <= longest ? 0 : PSXENOENT, tryOpen(name));
        }
    }
)

// The drive model of the emulator decides how a seek past the end fails.
CESTER_TEST(read_past_the_end, test_instance,
    if (!s_ourDisc || !pcsx_present()) return;
    s_systemErrors = 0;
    checkEq(-1, readSectors(1, s_sectors + 200, s_buffer));
    // Ten tries, and one more for giving up.
    checkEq(11, s_systemErrors);
    // CdromGetInt5errCode, also after a command that went well.
    uint8_t error[2] = {0, 0};
    A0(0x94, error, error + 1);
    checkEq(1, readSectors(1, 16, s_buffer));
    uint8_t later[2] = {0, 0};
    A0(0x94, later, later + 1);
    cester_assert_uint_eq(0x06, error[0]);
    cester_assert_uint_eq(0x10, error[1]);
    cester_assert_uint_eq(0x06, later[0]);
    cester_assert_uint_eq(0x10, later[1]);
)

// make-disc.lua opens and closes the lid, and changes the disc.
CESTER_TEST(the_lid_and_another_disc, test_instance,
    if (!s_ourDisc || !pcsx_present()) return;
    struct DirEntry entry;
    int fd = B0(0x32, "cdrom:SYSTEM.CNF;1", 1);
    checkEq(0, tryOpen("cdrom:\\DATABASE\\FILE.DAT;1"));
    pcsx_execSlot(0xd0);
    pcsx_execSlot(0xd1);
    delayMs(1000);
    // The same disc: the path table is read again, and the file is still good.
    checkAtLeast(B0(0x34, fd, s_buffer, 0x800), 1);
    B0(0x42, "cdrom:*", &entry);
    pcsx_execSlot(0xd0);
    pcsx_execSlot(0xd2);
    pcsx_execSlot(0xd1);
    delayMs(1000);
    B0(0x33, fd, 0, 0);
    for (int i = 0; i < 2; i++) {
        clearError();
        checkEq(-1, B0(0x34, fd, s_buffer, 0x800));
        checkEq(PSXEBUSY, lastError());
    }
    checkEq(0, B0(0x43, &entry));
    // \DATA has the place in the path table that \DATABASE had.
    checkEq(0, tryOpen("cdrom:\\DATA\\FILE.DAT;1"));
    checkEq(PSXENOENT, tryOpen("cdrom:\\DATABASE\\FILE.DAT;1"));
    B0(0x36, fd);
)

CESTER_BODY(
static void changeDisc(int slot) {
    pcsx_execSlot(0xd0);
    pcsx_execSlot(slot);
    pcsx_execSlot(0xd1);
    delayMs(1000);
}
)

// Here nextfile is the first call to meet the other disc.
CESTER_TEST(nextfile_and_another_disc, test_instance,
    if (!s_ourDisc || !pcsx_present()) return;
    struct DirEntry entry;
    changeDisc(0xd4);
    // firstfile2 borrows a free file, and spoils what is opened in it later.
    int spoiled = B0(0x32, "cdrom:SYSTEM.CNF;1", 1);
    int fd = B0(0x32, "cdrom:SYSTEM.CNF;1", 1);
    checkAtLeast(B0(0x34, fd, s_buffer, 0x800), 1);
    checkEq((int) &entry, B0(0x42, "cdrom:*", &entry));
    changeDisc(0xd2);
    for (int i = 0; i < 3; i++) checkEq(0, B0(0x43, &entry));
    // The retail kernel goes on to read the new disc in the file's place.
    for (int i = 0; (i < 2) && isOpenBiosPresent(); i++) {
        B0(0x33, fd, 0, 0);
        clearError();
        checkEq(-1, B0(0x34, fd, s_buffer, 0x800));
        checkEq(PSXEBUSY, lastError());
    }
    checkEq(0, B0(0x43, &entry));
    // open and firstfile2 are at home on the new one.
    checkEq(0, tryOpen("cdrom:\\DATA\\FILE.DAT;1"));
    checkEq((int) &entry, B0(0x42, "cdrom:*", &entry));
    checkEq((int) &entry, B0(0x43, &entry));
    // Now open meets the other disc first, and reads the same directory of it.
    // The retail kernel goes on with the list of that one.
    changeDisc(0xd4);
    checkEq(0, tryOpen("cdrom:SYSTEM.CNF;1"));
    if (isOpenBiosPresent()) checkEq(0, B0(0x43, &entry));
    B0(0x36, fd);
    B0(0x36, spoiled);
)

// The path table of the disc before stays in memory. The retail kernel uses it
// from the second call on, and reads the new disc in the place of the old files.
CESTER_TEST(a_disc_without_a_file_system, test_instance,
    if (!s_ourDisc || !pcsx_present() || !isOpenBiosPresent()) return;
    struct DirEntry entry;
    changeDisc(0xd4);
    int spoiled = B0(0x32, "cdrom:SYSTEM.CNF;1", 1);
    int fd = B0(0x32, "cdrom:SYSTEM.CNF;1", 1);
    checkAtLeast(B0(0x34, fd, s_buffer, 0x800), 1);
    checkEq((int) &entry, B0(0x42, "cdrom:*", &entry));
    changeDisc(0xd3);
    for (int i = 0; i < 3; i++) {
        B0(0x33, fd, 0, 0);
        clearError();
        checkEq(-1, B0(0x34, fd, s_buffer, 0x800));
        checkEq(PSXEBUSY, lastError());
    }
    checkEq(0, B0(0x43, &entry));
    for (int i = 0; i < 2; i++) checkEq(PSXEBUSY, tryOpen("cdrom:SYSTEM.CNF;1"));
    changeDisc(0xd4);
    // The disc the file was opened on is back.
    B0(0x33, fd, 0, 0);
    checkAtLeast(B0(0x34, fd, s_buffer, 0x800), 1);
    checkEq(0, tryOpen("cdrom:\\DATABASE\\FILE.DAT;1"));
    B0(0x36, fd);
    B0(0x36, spoiled);
)
