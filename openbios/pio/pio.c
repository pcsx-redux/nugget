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

#include "openbios/pio/pio.h"

#include <stdint.h>

#include "common/psxlibc/string.h"
#include "openbios/fileio/fileio.h"

struct pioInfo {
    void (*vector)();
    const char signature[124];
};

static const struct pioInfo *preHookInfo = (const struct pioInfo *)0x1f000080;
static const struct pioInfo *postHookInfo = (const struct pioInfo *)0x1f000000;

// The entry point's label. Its address tells a BIOS image from one linked to
// run out of a cartridge or RAM.
extern const char _reset[];
static int is_running_from_rom() { return _reset == (const char *)0xbfc00000; }

// The text fills its 44 bytes of the header, so there is no terminator to count
// on: the message of the cartridge starts right behind it. The retail kernels
// do not look at the last character, the dot.
static const char s_licenseText[] = "Licensed by Sony Computer Entertainment Inc";
static int is_licensed(const struct pioInfo *info) {
    return strncmp(info->signature, s_licenseText, sizeof(s_licenseText) - 1) == 0;
}

void runExp1PreHook() {
#if !defined(OPENBIOS_BOARD_SYS573) && !defined(OPENBIOS_BOARD_ZN1) && !defined(OPENBIOS_BOARD_ZN2)
    if (is_running_from_rom() && is_licensed(preHookInfo)) preHookInfo->vector();
#endif
}

void runExp1PostHook() {
#if !defined(OPENBIOS_BOARD_SYS573) && !defined(OPENBIOS_BOARD_ZN1) && !defined(OPENBIOS_BOARD_ZN2)
    if (!is_running_from_rom() || !is_licensed(postHookInfo)) return;
    psxprintf("PIO SHELL for PlayStation(tm)\n%s\n", postHookInfo->signature);
    postHookInfo->vector();
#endif
}
