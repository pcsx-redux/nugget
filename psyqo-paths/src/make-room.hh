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

#include <stdint.h>

#include "psyqo/buffer.hh"

namespace psyqo::paths {

// Makes the buffer hold that many elements at least, and returns whether it does. What it
// held is lost if it has to grow, so that both are never in the heap at once. One that is
// external cannot grow.
template <typename T>
bool makeRoom(Buffer<T>& buffer, uint32_t size) {
    // One whose allocation failed still has the size that was asked for.
    if (!buffer.data()) buffer.clear();
    if (buffer.size() >= size) return true;
    if (buffer.isExternal()) return false;
    buffer.clear();
    buffer.resize(size);
    if (buffer.data()) return true;
    buffer.clear();
    return false;
}

}  // namespace psyqo::paths
