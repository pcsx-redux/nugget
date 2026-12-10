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

/* Found in Pocket Tuner (SLPS-02218), and in Pocket MuuMuu (SCPS-10076) at different addresses:

        8005f89c 08 80 01 3c          lui             at,0x8008
        8005f8a0 14 00 3f ac          sw              ra,0x14(at)
        8005f8a4 06 80 01 3c          lui             at,0x8006
        8005f8a8 cc fb 20 ac          sw              zero,-0x434(at)
        8005f8ac 08 80 01 3c          lui             at,0x8008
        8005f8b0 18 00 24 ac          sw              a0,0x18(at)
        8005f8b4 08 80 01 3c          lui             at,0x8008
        8005f8b8 1c 00 25 ac          sw              a1,0x1c(at)
        8005f8bc 08 80 01 3c          lui             at,0x8008
        8005f8c0 24 00 26 ac          sw              a2,0x24(at)
        8005f8c4 08 80 01 3c          lui             at,0x8008
        8005f8c8 20 00 27 ac          sw              a3,0x20(at)
        8005f8cc 08 80 02 3c          lui             v0,0x8008
        8005f8d0 10 00 42 8c          lw              v0,0x10(v0)
        8005f8d4 00 00 00 00          nop
        8005f8d8 0a 00 40 14          bnez            v0,0x8005f904
        8005f8dc 00 00 00 00          nop
        8005f8e0 56 00 09 24          li              t1,0x56
        8005f8e4 b0 00 0a 24          li              t2,0xb0
        8005f8e8 09 f8 40 01          jalr            t2
        8005f8ec 00 00 00 00          nop
        8005f8f0 18 00 42 8c          lw              v0,0x18(v0)         ; C0 table entry 6, the exception handler
        8005f8f4 00 00 00 00          nop
        8005f8f8 70 00 42 24          addiu           v0,v0,0x70          ; its first patch slot
        8005f8fc 08 80 01 3c          lui             at,0x8008
        8005f900 10 00 22 ac          sw              v0,0x10(at)
        8005f904 87 7e 01 0c          jal             0x8005fa1c          ; does the slot already hold the hook?
        8005f908 00 00 00 00          nop
        8005f90c 1b 00 40 14          bnez            v0,0x8005f97c
        8005f910 00 00 00 00          nop
        8005f914 08 80 02 3c          lui             v0,0x8008
        8005f918 10 00 42 8c          lw              v0,0x10(v0)
        8005f91c 06 80 0a 3c          lui             t2,0x8006
        8005f920 70 fb 4a 25          addiu           t2,t2,-0x490
        8005f924 06 80 09 3c          lui             t1,0x8006
        8005f928 7c fb 29 25          addiu           t1,t1,-0x484
        8005f92c 00 00 43 8c          lw              v1,0x0(v0)          ; save the slot's first 3 words
        8005f930 00 00 00 00          nop
        8005f934 00 00 43 ad          sw              v1,0x0(t2)
        8005f938 04 00 4a 25          addiu           t2,t2,0x4
        8005f93c fb ff 49 15          bne             t2,t1,0x8005f92c
        8005f940 04 00 42 24          addiu           v0,v0,0x4
        8005f944 08 80 02 3c          lui             v0,0x8008
        8005f948 10 00 42 8c          lw              v0,0x10(v0)
        8005f94c 06 80 0a 3c          lui             t2,0x8006
        8005f950 08 fa 4a 25          addiu           t2,t2,-0x5f8
        8005f954 06 80 09 3c          lui             t1,0x8006
        8005f958 18 fa 29 25          addiu           t1,t1,-0x5e8
        8005f95c 00 00 43 8d          lw              v1,0x0(t2)          ; write the 4 hook words into the slot
        8005f960 00 00 00 00          nop
        8005f964 00 00 43 ac          sw              v1,0x0(v0)
        8005f968 04 00 4a 25          addiu           t2,t2,0x4
        8005f96c fb ff 49 15          bne             t2,t1,0x8005f95c
        8005f970 04 00 42 24          addiu           v0,v0,0x4
        8005f974 6b 2a 01 0c          jal             0x8004a9ac
        8005f978 00 00 00 00          nop
        8005f97c 08 80 1f 3c          lui             ra,0x8008
        8005f980 14 00 ff 8f          lw              ra,0x14(ra)
        8005f984 00 00 00 00          nop
        8005f988 08 00 e0 03          jr              ra
        8005f98c 00 00 00 00          nop

    The hook words are:

        8005fa08 06 80 02 3c          lui             v0,0x8006
        8005fa0c 5c fa 42 24          addiu           v0,v0,-0x5a4
        8005fa10 09 f8 40 00          jalr            v0
        8005fa14 00 00 00 00          nop

    This installs an SIO0 byte transfer handler into the first patch slot of the
    exception handler, used to talk to the PocketStation. On an SIO0 interrupt
    during a transfer, the hook moves one byte through the SIO0 data register,
    acknowledges the interrupt, and normally returns from the exception itself
    by reloading at, v0, v1, ra and EPC from the current thread's registers.
    Otherwise it runs the 3 saved slot words and returns into the exception
    handler.

    Our exception handler has the same layout as the retail one up to and
    including the patch slots, and the same register save area, so the hook
    works as is and we don't need to do anything special here.

    The game installs the hook from its interrupt handler, between the command and
    the data bytes of a card transfer, so this patch is marked quiet: logging it on
    the TTY delays the transfer enough to make it fail.

 */

// clang-format on

#ifndef GENERATE_HASHES

enum patch_behavior sio0_hook_1_execute(uint32_t* ra) { return PATCH_PASSTHROUGH; }

#else

#include "openbios/patches/hash.h"

static const uint8_t masks[] = {
    0, 0, 0, 1,  // 00
    1, 2, 0, 0,  // 10
    0, 1, 1, 1,  // 20
    1, 1, 1, 0,  // 30
};

static const uint8_t bytes[] = {
    0x18, 0x00, 0x42, 0x8c, 0x00, 0x00, 0x00, 0x00, 0x70, 0x00, 0x42, 0x24, 0x00, 0x00, 0x01, 0x3c,  // 00
    0x00, 0x00, 0x22, 0xac, 0x00, 0x00, 0x00, 0x0c, 0x00, 0x00, 0x00, 0x00, 0x1b, 0x00, 0x40, 0x14,  // 10
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x3c, 0x00, 0x00, 0x42, 0x8c, 0x00, 0x00, 0x0a, 0x3c,  // 20
    0x00, 0x00, 0x4a, 0x25, 0x00, 0x00, 0x09, 0x3c, 0x00, 0x00, 0x29, 0x25, 0x00, 0x00, 0x43, 0x8c,  // 30
};

uint32_t generate_hash_sio0_hook_1(uint32_t mask, unsigned len) {
    return patch_hash((const uint32_t *)bytes, (uint8_t *)&mask, len);
}

uint32_t generate_mask_sio0_hook_1() {
    uint32_t mask = 0;

    for (unsigned i = 0; i < 16; i++) {
        mask <<= 2;
        mask |= masks[15 - i];
    }

    return mask;
}
#endif
