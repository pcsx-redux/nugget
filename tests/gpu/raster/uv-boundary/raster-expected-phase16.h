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

// Expected values. U past the uploaded fixtures reads whatever VRAM
// is at that address; the values are from a console.

#include "raster-helpers.h"
#include "texture-fixtures.h"

// 8-bit: a texpage is 256 texels, 128 VRAM pixels wide. u=128..255 read the
// right half of the page, at VRAM x=640..703. The TEX15 fixture is uploaded
// there, and the values are its bytes looked up in CLUT8.
#define UV8_U128_V0  0x03e0u  /* VRAM x=640 */
#define UV8_U200_V0  0x0364u
#define UV8_U255_V0  0x0c7cu
// Row 255 is past the TEX8 upload; the test writes this index there.
#define UV8_V255_PROBE_INDEX 0x55u
#define UV8_U0_V255  expectedClut8Color(UV8_V255_PROBE_INDEX)

// 15-bit: a texpage is 256 texels wide at every depth, so u=64, 128
// and 255 read VRAM x=704, 768 and 895, past the 64-pixel TEX15
// upload. The test writes this texel at each of them first.
#define UV15_PROBE_TEXEL rasterVram555(5, 10, 20)
#define UV15_U64_V0  UV15_PROBE_TEXEL
#define UV15_U128_V0 UV15_PROBE_TEXEL
#define UV15_U255_V0 UV15_PROBE_TEXEL

// 4-bit: outside the 16-texel fixture pattern (u > 15): u=16 is pixel 516 nibble 0, u=255
// is pixel 575 nibble 3. The test writes these indices there.
#define UV4_U16_PROBE_INDEX  5u
#define UV4_U255_PROBE_INDEX 9u
#define UV4_U16_V0   expectedClut4Color(UV4_U16_PROBE_INDEX)
#define UV4_U255_V0  expectedClut4Color(UV4_U255_PROBE_INDEX)
