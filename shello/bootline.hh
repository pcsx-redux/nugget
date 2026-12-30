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

#pragma once

#include <stddef.h>
#include <stdint.h>

namespace shello {

// Finds the program SYSTEM.CNF boots and writes its path the way ISO9660Parser
// wants it: no device, no leading slash, '/' between directories, upper case,
// and a version number. It reads the file the way openbios/main/main.c does, so
// that a path rejected here is one the BIOS could not boot either.
enum class BootLine {
    FOUND,    // out holds the path
    MISSING,  // SYSTEM.CNF has no BOOT line, or an empty one
    UNKNOWN,  // not a plain path on the CD-ROM: leave it for the BIOS to deal with
};

// How much of a SYSTEM.CNF of this size counts. The BIOS reads one sector, and
// leaves out a word that the end of it may have cut.
inline size_t bootLineLength(const char *cnf, size_t fileSize) {
    size_t length = 2048;
    if (fileSize <= length) return fileSize;
    do length--;
    while (length && (cnf[length] != 0) && (cnf[length] != ' ') && ((cnf[length] < 9) || (cnf[length] > 13)));
    return length;
}

inline BootLine parseBootLine(const char *cnf, size_t length, char *out, size_t outSize) {
    const char *const end = cnf + length;
    auto isEol = [](char c) { return (c == '\r') || (c == '\n') || (c == 0); };
    auto isSpace = [](char c) { return (c == ' ') || ((c >= 9) && (c <= 13)); };
    auto upper = [](char c) { return ((c >= 'a') && (c <= 'z')) ? char(c - 32) : c; };

    const char *p = cnf;
    while (((end - p) < 4) || (p[0] != 'B') || (p[1] != 'O') || (p[2] != 'O') || (p[3] != 'T')) {
        while ((p < end) && !isEol(*p)) p++;
        if ((p >= end) || (*p == 0)) return BootLine::MISSING;
        p++;
    }
    p += 4;
    while ((p < end) && (*p != '=')) {
        if (!isSpace(*p)) return BootLine::MISSING;
        p++;
    }
    p++;
    while ((p < end) && isSpace(*p)) p++;
    if ((p >= end) || (*p == 0)) return BootLine::MISSING;

    // The BIOS keeps 127 characters, device included, and drops a longer path.
    size_t total = 0;
    while ((total < size_t(end - p)) && !isEol(p[total]) && !isSpace(p[total])) total++;
    if (total > 127) return BootLine::MISSING;

    static constexpr char c_device[] = "CDROM";
    for (unsigned i = 0; i < 5; i++, p++) {
        if ((p >= end) || (upper(*p) != c_device[i])) return BootLine::UNKNOWN;
    }
    while ((p < end) && (*p >= '0') && (*p <= '9')) p++;
    if ((p >= end) || (*p != ':')) return BootLine::UNKNOWN;
    p++;
    while ((p < end) && ((*p == '\\') || (*p == '/'))) p++;

    size_t size = 0;
    bool version = false;
    while ((p < end) && !isEol(*p) && !isSpace(*p)) {
        if (size + 3 >= outSize) return BootLine::UNKNOWN;
        char c = upper(*p++);
        if (c == '?') return BootLine::UNKNOWN;
        if (c == '\\') c = '/';
        if (c == ';') version = true;
        out[size++] = c;
    }
    if (size == 0) return BootLine::MISSING;
    if (!version) {
        out[size++] = ';';
        out[size++] = '1';
    }
    out[size] = 0;
    return BootLine::FOUND;
}

}  // namespace shello
