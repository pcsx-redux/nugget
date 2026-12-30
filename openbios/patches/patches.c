/*

MIT License

Copyright (c) 2021 PCSX-Redux authors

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

#include "openbios/patches/patches.h"

#include <stdint.h>

#include "common/syscalls/syscalls.h"
#include "openbios/patches/hash.h"
#include "openbios/sio0/pad.h"

struct patch {
    uint32_t hash;
    enum patch_behavior (*execute)(uint32_t* ra);
    const char* name;
    // The patch is issued from a timing sensitive context, such as an interrupt handler,
    // and the TTY is too slow to log it there.
    int quiet;
};

// The following has been automatically generated, do not edit.
// See generate.c if you need to make changes.

enum patch_behavior patch_card_info_1_execute(uint32_t* ra);
enum patch_behavior patch_card2_1_execute(uint32_t* ra);
enum patch_behavior patch_card2_2_execute(uint32_t* ra);
enum patch_behavior patch_pad_1_execute(uint32_t* ra);
enum patch_behavior patch_pad_2_execute(uint32_t* ra);
enum patch_behavior patch_pad_3_execute(uint32_t* ra);
enum patch_behavior remove_ChgclrPAD_1_execute(uint32_t* ra);
enum patch_behavior remove_ChgclrPAD_2_execute(uint32_t* ra);
enum patch_behavior send_pad_1_execute(uint32_t* ra);
enum patch_behavior send_pad_2_execute(uint32_t* ra);
enum patch_behavior send_pad_3_execute(uint32_t* ra);
enum patch_behavior clear_card_1_execute(uint32_t* ra);
enum patch_behavior custom_handler_1_execute(uint32_t* ra);
enum patch_behavior initgun_1_execute(uint32_t* ra);
enum patch_behavior patch_card_1_execute(uint32_t* ra);
enum patch_behavior patch_card_2_execute(uint32_t* ra);
enum patch_behavior patch_gte_1_execute(uint32_t* ra);
enum patch_behavior patch_gte_2_execute(uint32_t* ra);
enum patch_behavior patch_gte_3_execute(uint32_t* ra);
enum patch_behavior patch_gte_4_execute(uint32_t* ra);
enum patch_behavior sio0_hook_1_execute(uint32_t* ra);

static const uint32_t generic_hash_mask_b0 = 0xffc9a655;
static const uint32_t generic_hash_mask_c0 = 0x5aa45955;
static const unsigned generic_hash_len = 16;

static const struct patch B0patches[] = {
    {
        .hash = 0x5123f82a,
        .execute = patch_card_info_1_execute,
        .name = "_patch_card_info#1",
    },
    {
        .hash = 0x0bc81000,
        .execute = patch_card2_1_execute,
        .name = "_patch_card2#1",
    },
    {
        .hash = 0xc29df18f,
        .execute = patch_card2_2_execute,
        .name = "_patch_card2#2",
    },
    {
        .hash = 0xf803a6a6,
        .execute = patch_pad_1_execute,
        .name = "_patch_pad#1",
    },
    {
        .hash = 0x6dee1051,
        .execute = patch_pad_2_execute,
        .name = "_patch_pad#2",
    },
    {
        .hash = 0x012afc0a,
        .execute = patch_pad_3_execute,
        .name = "_patch_pad#3",
    },
    {
        .hash = 0xcef165ba,
        .execute = remove_ChgclrPAD_1_execute,
        .name = "_remove_ChgclrPAD#1",
    },
    {
        .hash = 0x5df8cc5d,
        .execute = remove_ChgclrPAD_2_execute,
        .name = "_remove_ChgclrPAD#2",
    },
    {
        .hash = 0xa1c49b0e,
        .execute = send_pad_1_execute,
        .name = "_send_pad#1",
    },
    {
        .hash = 0x561b6ad1,
        .execute = send_pad_2_execute,
        .name = "_send_pad#2",
    },
    {
        .hash = 0x47a37b01,
        .execute = send_pad_3_execute,
        .name = "_send_pad#3",
    },
};

static const struct patch C0patches[] = {
    {
        .hash = 0x2c111a17,
        .execute = clear_card_1_execute,
        .name = "_clear_card#1",
    },
    {
        .hash = 0x8e5abce3,
        .execute = custom_handler_1_execute,
        .name = "custom_handler#1",
    },
    {
        .hash = 0xeda3c399,
        .execute = initgun_1_execute,
        .name = "_initgun#1",
    },
    {
        .hash = 0xf737e813,
        .execute = patch_card_1_execute,
        .name = "_patch_card#1",
    },
    {
        .hash = 0x29ea5201,
        .execute = patch_card_2_execute,
        .name = "_patch_card#2",
    },
    {
        .hash = 0xb0ad3832,
        .execute = patch_gte_1_execute,
        .name = "_patch_gte#1",
    },
    {
        .hash = 0x5872d24d,
        .execute = patch_gte_2_execute,
        .name = "_patch_gte#2",
    },
    {
        .hash = 0xe7c35be6,
        .execute = patch_gte_3_execute,
        .name = "_patch_gte#3",
    },
    {
        .hash = 0x5d8eda43,
        .execute = patch_gte_4_execute,
        .name = "_patch_gte#4",
    },
    {
        .hash = 0x939a62da,
        .execute = sio0_hook_1_execute,
        .name = "sio0_hook#1",
        .quiet = 1,
    },
};

// end of auto generated code

// Printing a line takes longer than three CD-ROM sectors, with interrupts off:
// a game that asks for a table while it loads loses data (Smash Court). The
// retail kernels print nothing here. Build with LOG_PATCHES=true to see what
// is found.
#ifdef OPENBIOS_LOG_PATCHES
#define patch_log romsyscall_printf
#else
#define patch_log(...) ((void)0)
#endif

uint32_t g_patch_decoy_offset;

// Scratch for PATCH_DECOY callers, and the table pointing into it. The
// largest decoy write range is 11 words (_patch_pad#3).
uint32_t g_patch_decoy_scratch[16];
static uint32_t s_decoyTable[0x5c];
static uint32_t* s_decoyBase;

// The pad patches store at 0x3d8, 0x4e0 and 0x594 past entry 5Bh, and capture
// the functions at 0x7a0 (setPadOutputData), 0x884 (startPad) and 0x894
// (stopPad). This area covers 0x3d8 to 0x8a4.
#define PAD_DECOY_START 0x3d8
static uint32_t s_padDecoy[(0x894 + 16 - PAD_DECOY_START) / 4];

static void writeTrampoline(uint32_t offset, uint32_t target) {
    uint32_t* p = s_padDecoy + (offset - PAD_DECOY_START) / 4;
    p[0] = 0x3c080000 | (target >> 16);     // lui   $t0, %hi(target)
    p[1] = 0x35080000 | (target & 0xffff);  // ori   $t0, $t0, %lo(target)
    p[2] = 0x01000008;                      // jr    $t0
    p[3] = 0;                               // nop
}

void patch_decoy_pad() {
    writeTrampoline(0x7a0, (uint32_t)patch_setPadOutputData);
    writeTrampoline(0x884, (uint32_t)patch_startPad);
    writeTrampoline(0x894, (uint32_t)patch_stopPad);
    s_decoyBase = s_padDecoy;
    g_patch_decoy_offset = PAD_DECOY_START;
}

void* patch_hook(uint32_t* ra, enum patch_table table, void* realTable) {
    // already patched, bail out
    if ((ra[0] == 0) && (ra[1] == 0) && (ra[3] == 0)) return realTable;

    const uint32_t* hash_mask = NULL;

    const struct patch* patches = NULL;
    unsigned size = 0;
    char t = 'x';
    (void)t;  // only used by patch_log
    switch (table) {
        case PATCH_TABLE_B0:
            patches = B0patches;
            size = sizeof(B0patches) / sizeof(struct patch);
            t = 'B';
            hash_mask = &generic_hash_mask_b0;
            break;
        case PATCH_TABLE_C0:
            patches = C0patches;
            size = sizeof(C0patches) / sizeof(struct patch);
            t = 'C';
            hash_mask = &generic_hash_mask_c0;
            break;
    }

    uint32_t h = patch_hash(ra, hash_mask, generic_hash_len);

    while (size--) {
        if (patches->hash == h) {
            if (!patches->quiet) {
                patch_log("Found %c0 patch hash %08x \"%s\", issued from %p, executing...\n", t, h, patches->name, ra);
            }
            for (unsigned i = 0; i < sizeof(g_patch_decoy_scratch) / sizeof(g_patch_decoy_scratch[0]); i++)
                g_patch_decoy_scratch[i] = 0;
            s_decoyBase = g_patch_decoy_scratch;
            enum patch_behavior v = patches->execute(ra);
            if (v == PATCH_NOT_MATCHING) {
                patches++;
                continue;
            }
            if (v == PATCH_PASSTHROUGH) return realTable;
            if (v == PATCH_DECOY) {
                s_decoyTable[0x5b] = (uint32_t)s_decoyBase - g_patch_decoy_offset;
                syscall_flushCache();
                return s_decoyTable;
            }
            ra[0] = 0;
            ra[1] = 0;
            syscall_flushCache();
            return realTable;
        }
        patches++;
    }

    // Programs also read or change a table entry themselves, and may do so often: log the first few
    // callers, once each. A caller is stored before its line is printed, because it can be the code
    // that prints.
    static uint32_t* s_logged[8];
    for (unsigned i = 0; i < sizeof(s_logged) / sizeof(s_logged[0]); i++) {
        if (s_logged[i] == ra) break;
        if (s_logged[i]) continue;
        s_logged[i] = ra;
        patch_log("Couldn't find %c0 patch hash %08x issued from %p, continuing.\n", t, h, ra);
        break;
    }
    return realTable;
}
