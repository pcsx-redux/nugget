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

#include <stdint.h>

#include "psyqo/alloc.h"
#include "snitch_all.hpp"

// With the heap full, the only free block is the one the test frees, and the
// block it shrinks sits right below it.
TEST_CASE("shrinking the block below the first free one joins the two", "[alloc]") {
    constexpr size_t c_size = 64 * 1024;
    static void* blocks[1024];
    unsigned count = 0;
    for (size_t size = c_size; count < 1024; size /= 2) {
        while (count < 1024) {
            void* p = psyqo_malloc(size);
            if (!p) break;
            blocks[count++] = p;
        }
        if (size == 0) break;
    }
    bool full = psyqo_malloc(0) == nullptr;
    auto low = reinterpret_cast<uintptr_t>(blocks[0]);
    auto high = reinterpret_cast<uintptr_t>(blocks[1]);
    if (low > high) {
        auto p = blocks[0];
        blocks[0] = blocks[1];
        blocks[1] = p;
    }
    uintptr_t distance = low > high ? low - high : high - low;

    psyqo_free(blocks[1]);
    void* shrunk = psyqo_realloc(blocks[0], 16);
    void* joined = psyqo_malloc(c_size + c_size / 2);

    psyqo_free(joined);
    psyqo_free(shrunk);
    for (unsigned i = 2; i < count; i++) psyqo_free(blocks[i]);

    REQUIRE(full);
    REQUIRE(distance == c_size + 8);
    REQUIRE(shrunk == blocks[0]);
    REQUIRE(joined != nullptr);
}
