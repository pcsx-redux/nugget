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

#include "common/util/decoder.hh"

// The word a store leaves behind, going by the decoder.
extern "C" uint32_t decoder_merge(uint32_t code, uint32_t base, uint32_t value, uint32_t old) {
    Mips::GPRRegs gpr = {};
    gpr.n.a0 = base;
    gpr.n.a1 = value;
    Mips::Decoder::Instruction instruction(code);
    const uint32_t mask = instruction.getStoreMask(gpr);
    const uint32_t stored = instruction.getValueToStore(gpr, nullptr);
    if ((stored & ~mask) != 0) return 0;
    return (old & ~mask) | stored;
}
