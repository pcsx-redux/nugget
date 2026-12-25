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
#include "openbios/sio0/pad.h"

/* Found in Newman Haas Racing PAL, issued from 80019dc4.

    Known by what it does on the SCPH-5502's kernel, not by its code: it writes
    four words from 0x3d8 and four from 0x4e0 past entry 5Bh of the B0 table,
    and keeps a pointer to the function at 0x7a0, which sets the data to send
    to the pads. With that data set, the pads get its bytes. Without the eight
    words they get 1 for each byte that is not 0.

    That is the behavior of _send_pad#1 and #2, so this is answered the same
    way. See sio0/driver.c for more details.

    No offsets are checked here: any patch of this function has to write at
    these places to work on a retail kernel, and the decoy area has room for
    704 bytes from the second one before it gets to the captured function.

 */

#ifndef GENERATE_HASHES

enum patch_behavior send_pad_3_execute(uint32_t* ra) {
    patch_send_pad();
    patch_decoy_pad();
    return PATCH_DECOY;
}

#else

#include <stdio.h>
#include <stdlib.h>

/* The hash OpenBIOS computed for the caller. It is only right for the mask it
   was computed with: after a change of the mask, take the new hash from the
   log of a LOG_PATCHES=true build. */
uint32_t generate_hash_send_pad_3(uint32_t mask, unsigned len) {
    if ((mask != 0xffc9a655) || (len != 16)) {
        fprintf(stderr, "_send_pad#3: the B0 mask is now %08x, its hash has to be taken from the log again\n", mask);
        exit(1);
    }
    return 0x47a37b01;
}

uint32_t generate_mask_send_pad_3() { return 0; }
#endif
