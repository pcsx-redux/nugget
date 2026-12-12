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

#include <stdint.h>

#include "openbios/patches/patches.h"

// clang-format off

/* Found in Hitmen's Minimum demo (WURST2K.EXE):

                             _patch_gte
        80024954 e8 ff bd 27          addiu           sp,sp,-0x18
        80024958 10 00 bf af          sw              ra,0x10(sp)
        8002495c 93 88 00 0c          jal             EnterCriticalSection
        80024960 00 00 00 00          _nop
        80024964 cc 9e 00 0c          jal             GetC0Table
        80024968 00 00 00 00          _nop
        8002496c 08 80 04 3c          lui             a0,0x8008
        80024970 20 65 84 24          addiu           a0,a0,0x6520
        80024974 18 00 46 90          lbu             a2,0x18(v0)
        80024978 18 00 87 24          addiu           a3,a0,0x18
        8002497c 28 00 c5 24          addiu           a1,a2,0x28
        80024980 21 30 a0 00          move            a2,a1
                             LAB_80024984
        80024984 00 00 a3 8c          lw              v1,0x0(a1)
        80024988 00 00 82 8c          lw              v0,0x0(a0)=>matching_eh_start
        8002498c 00 00 00 00          nop
        80024990 0c 00 62 14          bne             v1,v0,LAB_800249c4
        80024994 04 00 84 24          _addiu          a0,a0,0x4
        80024998 fa ff 87 14          bne             a0,a3,LAB_80024984
        8002499c 04 00 a5 24          _addiu          a1,a1,0x4
        800249a0 21 28 c0 00          move            a1,a2
        800249a4 08 80 04 3c          lui             a0,0x8008
        800249a8 38 65 84 24          addiu           a0,a0,0x6538
        800249ac 1c 00 83 24          addiu           v1,a0,0x1c
                             LAB_800249b0
        800249b0 00 00 82 8c          lw              v0,0x0(a0)=>new_eh_start
        800249b4 04 00 84 24          addiu           a0,a0,0x4
        800249b8 00 00 a2 ac          sw              v0,0x0(a1)
        800249bc fc ff 83 14          bne             a0,v1,LAB_800249b0
        800249c0 04 00 a5 24          _addiu          a1,a1,0x4
                             LAB_800249c4
        800249c4 c9 9e 00 0c          jal             FlushCache
        800249c8 00 00 00 00          _nop
        800249cc 54 86 00 0c          jal             ExitCriticalSection
        800249d0 00 00 00 00          _nop
        800249d4 10 00 bf 8f          lw              ra,0x10(sp)
        800249d8 18 00 bd 27          addiu           sp,sp,0x18
        800249dc 08 00 e0 03          jr              ra
        800249e0 00 00 00 00          _nop

                             matching_eh_start
        80086520 04 00 41 af          sw              at,0x4(k0)
        80086524 08 00 42 af          sw              v0,0x8(k0)
        80086528 0c 00 43 af          sw              v1,0xc(k0)
        8008652c 7c 00 5f af          sw              ra,0x7c(k0)
        80086530 00 70 03 40          mfc0            v1,EPC
        80086534 00 00 00 00          nop
                             new_eh_start
        80086538 04 00 41 af          sw              at,0x4(k0)
        8008653c 08 00 42 af          sw              v0,0x8(k0)
        80086540 00 68 02 40          mfc0            v0,Cause
        80086544 0c 00 43 af          sw              v1,0xc(k0)
        80086548 00 70 03 40          mfc0            v1,EPC
        8008654c 7c 00 5f af          sw              ra,0x7c(k0)
        80086550 00 00 00 00          nop

    Same as _patch_gte#1, with the same match and replacement blocks, but
    compiled differently: it reads the exception handler pointer
    out of the C0 table with a byte load instead of a word load.

    This patch fixes older versions of the exception handler, which didn't
    take GTE instructions into account properly. Our exception handler is
    correct, so no patch nor behavior change is necessary. Let the patch through.

 */

// clang-format on

#ifndef GENERATE_HASHES

enum patch_behavior patch_gte_4_execute(uint32_t* ra) { return PATCH_PASSTHROUGH; }

#else

#include "openbios/patches/hash.h"

static const uint8_t masks[] = {
    1, 1, 0, 0,  // 00
    0, 0, 0, 0,  // 10
    0, 0, 0, 0,  // 20
    0, 0, 1, 1,  // 30
};

static const uint8_t bytes[] = {
    0x08, 0x80, 0x04, 0x3c, 0x20, 0x65, 0x84, 0x24, 0x18, 0x00, 0x46, 0x90, 0x18, 0x00, 0x87, 0x24,  // 00
    0x28, 0x00, 0xc5, 0x24, 0x21, 0x30, 0xa0, 0x00, 0x00, 0x00, 0xa3, 0x8c, 0x00, 0x00, 0x82, 0x8c,  // 10
    0x00, 0x00, 0x00, 0x00, 0x0c, 0x00, 0x62, 0x14, 0x04, 0x00, 0x84, 0x24, 0xfa, 0xff, 0x87, 0x14,  // 20
    0x04, 0x00, 0xa5, 0x24, 0x21, 0x28, 0xc0, 0x00, 0x08, 0x80, 0x04, 0x3c, 0x38, 0x65, 0x84, 0x24,  // 30
};

uint32_t generate_hash_patch_gte_4(uint32_t mask, unsigned len) {
    return patch_hash((const uint32_t *)bytes, (uint8_t *)&mask, len);
}

uint32_t generate_mask_patch_gte_4() {
    uint32_t mask = 0;

    for (unsigned i = 0; i < 16; i++) {
        mask <<= 2;
        mask |= masks[15 - i];
    }

    return mask;
}
#endif
