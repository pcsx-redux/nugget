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

#include "openbios/cdrom/filesystem.h"

#include <stdint.h>

#include "common/psxlibc/ctype.h"
#include "common/psxlibc/direntry.h"
#include "common/psxlibc/stdio.h"
#include "common/psxlibc/string.h"
#include "common/util/util.h"
#include "openbios/cdrom/cdrom.h"
#include "openbios/cdrom/helpers.h"
#include "openbios/kernel/util.h"

// The retail kernels have no bound on any of these copies of a path. A path
// that does not fit names no file here.
#define PATH_SIZE 128

char g_cdromCWD[PATH_SIZE];

struct PathTableEntry {
    uint32_t ID, parentID, LBA;
    char name[32];
};

struct DirectoryEntry {
    uint32_t LBA, size;
    // ISO 9660 level 1 has up to 14 characters, version included.
    char name[16];
};

static int s_rootDirectorySector;
// Of the disc the path table is from. 0 when loading it from another one failed.
static uint32_t s_currentDiscHash;

static int s_pathTableSize;
static int s_pathTableLocation;
static int s_pathTableCount;
static struct PathTableEntry s_pathTable[44];

static int s_cachedDirectoryEntryID;
static int s_directoryEntryCount;
static struct DirectoryEntry s_cachedDirectoryEntry[40];

static int s_foundDirectoryEntry;

int cdromReadPathTable() {
    s_currentDiscHash = 0;
    if (cdromBlockReading(1, 16, g_readBuffer) != 1) return 0;
    if (strncmp(g_readBuffer + 1, "CD001", 5) != 0) return 0;

    const uint32_t *const buffer = (uint32_t *)g_readBuffer;
    s_pathTableSize = buffer[132 / 4];
    s_rootDirectorySector = load32Unaligned(buffer, 158);
    uint32_t hash = buffer[80 / 4];
    uint32_t lba = s_pathTableLocation = buffer[140 / 4];

    if (cdromBlockReading(1, lba, g_readBuffer) != 1) return 0;
    for (const uint32_t *ptr = buffer; ((uint8_t *)ptr) < (g_readBuffer + sizeof(g_readBuffer)); ptr++) hash ^= *ptr;

    const uint8_t *ptr = g_readBuffer;
    struct PathTableEntry *entry = s_pathTable;
    int entryID = 1;
    while ((ptr < g_readBuffer + sizeof(g_readBuffer)) && (entryID <= sizeof(s_pathTable) / sizeof(s_pathTable[0]))) {
        if (!ptr[0]) break;
        entry->LBA = load32Unaligned(ptr, 2);
        // ...why? it's literally the array entry number.
        entry->ID = entryID;
        // Yes. I can't even.
        entry->parentID = ptr[6] + ptr[7];
        unsigned entrySize = ptr[0];
        unsigned nameSize = entrySize < sizeof(entry->name) ? entrySize : sizeof(entry->name) - 1;
        memcpy(entry->name, ptr + 8, nameSize);
        entry->name[nameSize] = 0;
        if (entrySize & 1) {
            ptr += entrySize + 9;
        } else {
            ptr += entrySize + 8;
        }
        entry++;
        entryID++;
    }
    s_cachedDirectoryEntryID = 0;
    s_pathTableCount = entryID - 1;
    s_currentDiscHash = hash ? hash : 1;  // 0 means that nothing is loaded
    return 1;
}

// The drive reports an open lid once, so a load that failed is tried again.
static int checkPathTable() {
    int isLost = (s_currentDiscHash == 0) && (s_pathTableCount != 0);
    if (!(cdromBlockGetStatus() & 0x10) && !isLost) return 1;
    return cdromReadPathTable();
}

static int findDirectoryID(int parentID, const char *name) {
    struct PathTableEntry *entry = s_pathTable;

    for (int id = 0; id < s_pathTableCount; id++, entry++) {
        if ((entry->parentID == parentID) && (strcmp(entry->name, name)) == 0) return id + 1;
    }
    return -1;
}

static int readDirectory(int entryID) {
    if (s_cachedDirectoryEntryID == entryID) return 1;
    if (cdromBlockReading(1, s_pathTable[entryID - 1].LBA, g_readBuffer) != 1) return -1;

    struct DirectoryEntry *entry = s_cachedDirectoryEntry;
    int count = 0;
    uint8_t *ptr = g_readBuffer;
    while ((ptr < (g_readBuffer + sizeof(g_readBuffer))) &&
           (entry < s_cachedDirectoryEntry + sizeof(s_cachedDirectoryEntry) / sizeof(s_cachedDirectoryEntry[0])) &&
           ptr[0]) {
        entry->LBA = load32Unaligned(ptr, 2);
        entry->size = load32Unaligned(ptr, 10);
        uint8_t nameSize = ptr[32];
        if (nameSize >= sizeof(entry->name)) nameSize = sizeof(entry->name) - 1;
        memcpy(entry->name, ptr + 33, nameSize);
        entry->name[nameSize] = 0;
        entry++;
        ptr += ptr[0];
        count++;
    }

    s_directoryEntryCount = count;
    s_cachedDirectoryEntryID = entryID;

    return 1;
}

static int patternMatches(const char *str, const char *pattern) {
    char c, p;

    while ((c = *str++)) {
        p = *pattern++;
        if ((p != '?') && (p != c)) return 0;
    }

    p = *pattern;
    if ((p != 0) && (p != '?')) return 0;
    return 1;
}

// This code is really convoluted, but that's really how the
// generated assembly reads. There's definitely possible
// improvements for it. Also it seems horribly buggy.
// Very likely only works for the root directory.
// Luckily, that's all what the bios really needs to do
// in order to read the SYSTEM.CNF and main binary.
// Coupled with the other bug that makes it impossible
// to read sector-spans that start beyond sector 4500,
// the bios cd functions are virtually unusable.
static int findNextDirectory(int directoryID, char *name) {
    directoryID = findDirectoryID(directoryID, name);
    if (directoryID == -1) name[0] = 0;
    return directoryID;
}
static int findDirectoryEntryForFilename(int id, const char *filename) {
    static char fullFilename[PATH_SIZE];
    unsigned size = strlen(filename);
    if (filename[0] != '\\') size += strlen(g_cdromCWD) + 1;
    if (size >= sizeof(fullFilename)) return -1;
    if (filename[0] == '\\') {
        strcpy(fullFilename, filename);
    } else {
        strcpy(fullFilename, g_cdromCWD);
        strcat(fullFilename, "\\");
        strcat(fullFilename, filename);
    }

    int depth = 0;
    char *src = fullFilename;
    int directoryID = 1;

    while (1) {
        int isDirectory = 0;

        char *localName = src + 1;
        while (1) {
            char c = *++src;

            if (c == '\\') {
                isDirectory = 1;
                break;
            } else if (c == 0) {
                isDirectory = 0;
                break;
            }
        }
        *src = 0;

        if (isDirectory) {
            directoryID = findNextDirectory(directoryID, localName);
            if (directoryID == -1) {
                // Directory localName not found
                break;
            }
            depth++;

            if (depth >= 8) {
                break;
            }
            continue;
        }

        if (readDirectory(directoryID) != 1) {
            // Cannot read directory directoryID
            break;
        }

        int count = s_directoryEntryCount;
        // this makes no sense, starting at 'id'; why is it a parameter?
        for (struct DirectoryEntry *entry = s_cachedDirectoryEntry + id; id < count; id++, entry++) {
            if (patternMatches(entry->name, localName)) return s_foundDirectoryEntry = id;
        }
        return -1;
    }
    return -1;
}

int dev_cd_open(struct File *file, const char *filename, int mode) {
    if (!checkPathTable()) {
        file->errno = PSXEBUSY;
        return -1;
    }

    // Not on the stack, which belongs to the caller and can be small.
    static char canonicalFilename[PATH_SIZE];
    int id = -1;
    const char *const version = strchr(filename, ';') ? "" : ";1";
    if ((strlen(filename) + strlen(version)) < sizeof(canonicalFilename)) {
        char *ptr = canonicalFilename;
        while ((*ptr++ = toupper(*filename++)));
        strcat(canonicalFilename, version);
        id = findDirectoryEntryForFilename(0, canonicalFilename);
    }
    if (id == -1) {
        file->errno = PSXENOENT;
        return -1;
    }

    file->LBA = s_cachedDirectoryEntry[id].LBA;
    file->length = s_cachedDirectoryEntry[id].size;
    file->offset = 0;
    file->errno = PSXENOERR;
    file->deviceId = s_currentDiscHash;

    return 0;
}

int dev_cd_read(struct File *file, void *buffer_, int size) {
    char *buffer = (char *)buffer_;
    if ((size & 0x7ff) || (file->offset & 0x7ff) || (size < 0) || (file->offset >= file->length)) {
        file->errno = PSXEINVAL;
        return -1;
    }

    // The retail kernels ask the drive for no sectors here, which fails in a
    // way that ends in SystemError. The answer is theirs.
    if (size == 0) {
        file->errno = PSXEBUSY;
        return -1;
    }

    size >>= 11;
    if (!checkPathTable() || (s_currentDiscHash != file->deviceId) ||
        (cdromBlockReading(size, file->LBA + (file->offset >> 11), buffer) != size)) {
        file->errno = PSXEBUSY;
        return -1;
    }

    size <<= 11;
    int offset = file->offset;
    if (file->length < (offset + size)) size = file->length - offset;
    file->offset = offset + size;

    return size;
}

// A(A4h). Unlike open, it takes the path as it is: without a device, in
// capitals, with the version. As in the retail kernel, the answer is 0 for a
// path that names nothing and for the root, and -1 for the first record of a
// directory, which is the directory itself. Without a disc, or with one that has
// no file system, it is -1. The retail kernel goes on with what it knows of the
// disc before that one.
int cdromGetLBN(const char *filename) {
    if (!checkPathTable()) return -1;
    const char *path = *filename ? filename : g_cdromCWD;
    if (!path[0] || ((path[0] == '\\') && !path[1])) return 0;
    int id = findDirectoryEntryForFilename(0, filename);
    if (id == -1) return 0;
    if (id == 0) return -1;
    return s_cachedDirectoryEntry[id].LBA;
}

static int s_cdFirstFileErrno;
static int s_cdFirstFileSkipDirectoryCheck;
static int s_cdFirstFileDirectoryEntryID;
static uint32_t s_cdFirstFileDiscHash;
static char s_cdFirstFilePattern[PATH_SIZE];

struct DirEntry *dev_cd_firstFile(struct File *file, const char *filename, struct DirEntry *entry) {
    if (!cdromReadPathTable()) {
        s_cdFirstFileErrno = PSXEBUSY;
        return NULL;
    }
    s_cdFirstFileDiscHash = s_currentDiscHash;
    char *ptr = s_cdFirstFilePattern;
    // A "*" extends the pattern to 20 characters, directory included, so in a
    // directory it misses the longer names. The retail kernels do the same.
    char *const wildcardEnd = s_cdFirstFilePattern + 20;
    char c = '*';
    if (*filename) {
        while ((c = *filename++) && (c != '*')) {
            if (ptr == (s_cdFirstFilePattern + sizeof(s_cdFirstFilePattern) - 1)) {
                s_cdFirstFilePattern[0] = 0;
                s_cdFirstFileErrno = PSXENOENT;
                return NULL;
            }
            *ptr++ = toupper(c);
        }
    }
    if (c == '*') {
        while (ptr < wildcardEnd) *ptr++ = '?';
    }
    *ptr = 0;
    s_foundDirectoryEntry = 0;
    s_cdFirstFileSkipDirectoryCheck = 1;
    entry = dev_cd_nextFile(file, entry);
    s_cdFirstFileDirectoryEntryID = s_cachedDirectoryEntryID;
    return entry;
}

struct DirEntry *dev_cd_nextFile(struct File *file, struct DirEntry *entry) {
    // On another disc there is no next one, until the next firstfile.
    if (!checkPathTable() || (s_currentDiscHash != s_cdFirstFileDiscHash)) {
        s_cdFirstFileErrno = PSXEBUSY;
        return NULL;
    }
    if ((!s_cdFirstFileSkipDirectoryCheck) && (s_cachedDirectoryEntryID != s_cdFirstFileDirectoryEntryID)) return NULL;
    s_cdFirstFileSkipDirectoryCheck = 0;
    int id;
    if ((id = findDirectoryEntryForFilename(s_foundDirectoryEntry + 1, s_cdFirstFilePattern)) == -1) {
        s_cdFirstFileErrno = PSXENOENT;
        return NULL;
    }
    s_foundDirectoryEntry = id;
    entry->attributes = 0;
    entry->LBA = s_cachedDirectoryEntry[id].LBA;
    entry->size = s_cachedDirectoryEntry[id].size;
    strcpy(entry->name, s_cachedDirectoryEntry[id].name);
    return entry;
}

int dev_cd_chdir(struct File *file, char *name) {
    char *ptr = g_cdromCWD;
    char c;
    while ((c = *name++) && (ptr < (g_cdromCWD + sizeof(g_cdromCWD) - 1))) *ptr++ = toupper(c);
    *ptr = 0;
    return cdromReadPathTable();
}
