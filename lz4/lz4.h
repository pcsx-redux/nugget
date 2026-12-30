/*

MIT License

Copyright (c) 2025 PCSX-Redux authors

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

/**
 * @brief Decompress a block of lz4 compressed data.
 *
 * @details This function decompresses a block of lz4 compressed data. The
 * source pointer should point to the start of the compressed data, and
 * sourceEnd should point to the end of the compressed data. The dest
 * pointer should point to a buffer that is large enough to hold the
 * decompressed data, as the function does not perform any bounds checking.
 * The function can decompress data in place, with the compressed data at
 * the very end of the buffer used to store the decompressed data. That
 * buffer has to extend past the decompressed size, or the output overwrites
 * compressed data which has not been read yet: (compressedSize >> 8) + 32
 * bytes are always enough. The compressed data is lost then, overwritten in
 * part or in whole by the decompressed data.
 *
 * @note Two implementations exist, with the same contract: lz4.c, the
 * smallest, and lz4-mips.S, a MIPS version roughly a quarter faster at
 * about two and a half times the code size. Link one of them. Both need the
 * same extra room when decompressing in place.
 *
 * @note The function does not check for the validity of the
 * compressed data. If the data is corrupted, this will likely result
 * in a crash or an infinite loop. The caller is responsible for
 * ensuring that the data is valid and that the destination buffer
 * is large enough to hold the decompressed data.
 *
 * @param source The pointer to the start of the compressed data.
 * @param sourceEnd The pointer to the end of the compressed data.
 * @param dest The pointer to the destination buffer where the
 * decompressed data will be stored.
 */
#ifdef __cplusplus
extern "C" {
#endif

void lz4_decompress_block(const void* source, const void* sourceEnd, void* dest);

#ifdef __cplusplus
}
#endif
