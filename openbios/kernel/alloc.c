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

#include "openbios/kernel/alloc.h"

#include <stddef.h>
#include <stdint.h>

/*

This allocator gives the same addresses, the same failures and the same heap
contents as the retail kernel's, which were recorded over random sequences of
calls. The same code serves the user heap, A(33h) to A(39h), and the kernel
heap, B(00h), B(01h) and C(08h).

A block is a one-word header followed by its data. The header holds the size
of the data in bytes, and bit 0 is set when the block is free. Blocks follow
each other from the base of the heap to a word holding END_OF_BLOCKS. The
memory above that word is not in any block. Freeing a block only sets its bit:
free neighbours get merged by the searches of malloc and realloc.

The retail behaviour below looks wrong, and programs can see all of it:

 - malloc fails with -1 if the last block it saw is in use, and 0 if it is
   free. If there is no block yet it fails with 0, and the heap loses its first
   word.
 - InitHeap's size does not count END_OF_BLOCKS, which can land right after
   the heap. Once it does, a malloc that needs more room gets it there, past
   the end: as much as the size of the heap, or what it asked for if that is
   more. The heap then ends after that.
 - realloc merges the free blocks behind the one it grows without counting
   their headers, so the header after them is no longer where the sizes say.
 - realloc can take memory from above END_OF_BLOCKS, but malloc keeps adding
   blocks where it would have before that, inside the block that grew. With
   less than three words left there, it takes all it needs, past the end of
   the heap.
 - A heap whose size is not a multiple of 4 can break by itself once it grows
   past its end.

Where the retail kernel walks out of memory or never returns, malloc and
realloc fail with 0. They also return 0 where retail returns a leftover value:
malloc before any InitHeap, and realloc to a size of 0. InitHeap rounds its
address up to a multiple of 4, where retail crashes.

*/

#define END_OF_BLOCKS 0xfffffffe
#define FREE_BIT 1
#define FAILED_IN_USE ((void *)-1)

#if defined(OPENBIOS_BOARD_ZN1) || defined(OPENBIOS_BOARD_ZN2)
#define RAM_WINDOW 0x01000000
#else
#define RAM_WINDOW 0x00800000
#endif

struct Heap {
    uint32_t *base;
    // Where malloc adds blocks, and how far it can go.
    uint32_t *top, *limit;
    // Where the next search starts.
    uint32_t *rover;
    size_t size;
};

static struct Heap s_userHeap;
static struct Heap s_kernHeap;

// The header after a block with this header. NULL if the heap is damaged so
// that there is none: going there would leave memory, or go around in circles.
static __attribute__((section(".ramtext"))) uint32_t *nextBlock(uint32_t *block, uint32_t header) {
    uint32_t *next = block + 1 + (header >> 2);
    uintptr_t address = (uintptr_t)next & 0x1fffffff;
    int inMemory = (address < RAM_WINDOW) || ((address >= 0x1f800000) && (address < 0x1f800400));
    return (inMemory && (next > block)) ? next : NULL;
}

static __attribute__((section(".ramtext"))) void heapInit(struct Heap *heap, void *base, size_t size) {
    heap->base = (uint32_t *)(((uintptr_t)base + 3) & ~3);
    heap->top = NULL;
    heap->limit = heap->base + size / 4;
    heap->size = size;
    *heap->base = 0;
}

// What the retail malloc leaves in these registers, see libcheap.s.
struct HeapRegisters {
    uint32_t v1, a0, a1, a2, a3;
};

static __attribute__((section(".ramtext"))) void *heapMalloc(struct Heap *heap, size_t size,
                                                             struct HeapRegisters *regs) {
    size = (size + 3) & ~3;
    regs->v1 = 0;
    regs->a0 = size;
    if (!heap->base) return NULL;
    int empty = !heap->top;
    if (empty) {
        if (heap->base > heap->limit) return NULL;
        *heap->base = END_OF_BLOCKS;
    }
    uint32_t *top = empty ? heap->base : heap->top;

    uint32_t *block = empty ? heap->base : heap->rover;
    uint32_t *lastFree = NULL;
    int wrapped = 0;
    while (1) {
        uint32_t header = *block;
        if (header == END_OF_BLOCKS) {
            if (!wrapped) {
                wrapped = 1;
                lastFree = NULL;
                block = heap->base;
                continue;
            }
            // Add a free block at the top, and look again. If realloc moved the
            // end of the blocks, this is not the block that was found, and the
            // loop goes on until the heap is full.
            uint32_t added = size;
            if ((top == heap->limit) && size) {
                // The search would never get to what is added here.
                if (block != top) return NULL;
                if (heap->size > added) added = heap->size;
                uint32_t *limit = nextBlock(top, added);
                if (!limit) return NULL;
                heap->limit = limit;
            }
            uint32_t words = added / 4;
            if ((top >= heap->limit) || (words >= (uint32_t)(heap->limit - top))) {
                regs->a0 = (uint32_t)(top + 1);
                regs->a1 = size < heap->size ? size : heap->size;
                regs->v1 = size < heap->size ? heap->size : size;
                if (empty) {
                    heap->base++;
                    return NULL;
                }
                heap->rover = lastFree ? lastFree : block;
                if (!lastFree) regs->v1 = (uint32_t)FAILED_IN_USE;
                return lastFree ? NULL : FAILED_IN_USE;
            }
            *top = added | FREE_BIT;
            if (size) regs->a1 = size < heap->size ? size : heap->size;
            regs->a2 = added;
            top += 1 + words;
            *top = END_OF_BLOCKS;
            heap->top = top;
            empty = 0;
            if (lastFree) block = lastFree;
            continue;
        }
        uint32_t available = header & ~FREE_BIT;
        if ((header & FREE_BIT) && (available >= size)) {
            if (available > size) block[1 + size / 4] = (available - size - 4) | FREE_BIT;
            *block = size;
            heap->rover = block;
            regs->v1 = 1;
            regs->a0 = header;
            return block + 1;
        }
        uint32_t *next = nextBlock(block, header);
        if (!next) return NULL;
        if (header & FREE_BIT) {
            // END_OF_BLOCKS does not have the bit.
            if (*next & FREE_BIT) {
                uint32_t merged = available + 4 + (*next & ~FREE_BIT);
                // A damaged size: the retail kernel can merge it forever.
                if (merged <= available) return NULL;
                *block = merged | FREE_BIT;
                continue;
            }
            lastFree = block;
        } else {
            lastFree = NULL;
        }
        block = next;
    }
}

static __attribute__((section(".ramtext"))) void heapFree(void *ptr) {
    if (ptr) ((uint32_t *)ptr)[-1] |= FREE_BIT;
}

static __attribute__((section(".ramtext"))) void *heapRealloc(struct Heap *heap, void *ptr, size_t size) {
    struct HeapRegisters unused;
    if (!ptr) return heapMalloc(heap, size, &unused);
    if (size == 0) {
        heapFree(ptr);
        return NULL;
    }

    size_t rounded = (size + 3) & ~3;
    uint32_t *block = (uint32_t *)ptr - 1;
    // Set only if the caller had freed the block already. It stays so.
    uint32_t wasFree = *block & FREE_BIT;
    uint32_t have = *block & ~FREE_BIT;
    uint32_t *next = nextBlock(block, have);
    while (next && (have < rounded)) {
        uint32_t header = *next;
        if (header == END_OF_BLOCKS) {
            uint32_t added = rounded - have;
            // Words on one side, bytes on the other, and less than nothing is a lot.
            uint32_t room = heap->limit - next - 3;
            uint32_t *end = nextBlock(next - 1, added);
            if ((room >= added) && end) {
                *next = added | FREE_BIT;
                *end = END_OF_BLOCKS;
                have = rounded;
            }
            break;
        }
        if (!(header & FREE_BIT)) break;
        have += header & ~FREE_BIT;
        next = nextBlock(next, header);
    }
    *block = have | wasFree;
    if (have >= rounded) {
        if (have > rounded) block[1 + rounded / 4] = (have - rounded - 4) | FREE_BIT;
        *block = rounded | wasFree;
        return ptr;
    }

    uint8_t *moved = heapMalloc(heap, size, &unused);
    // The retail kernel only checks for 0: it copies the block to address -1,
    // and crashes.
    if (!moved || (moved == FAILED_IN_USE)) return NULL;
    // This is the new size, so it reads past the end of the old block.
    const uint8_t *from = ptr;
    for (size_t i = 0; i < size; i++) moved[i] = from[i];
    heapFree(ptr);
    return moved;
}

__attribute__((section(".ramtext"))) void *userMalloc(size_t size, struct HeapRegisters *regs) {
    return heapMalloc(&s_userHeap, size, regs);
}
__attribute__((section(".ramtext"))) void *user_realloc(void *ptr, size_t size) {
    return heapRealloc(&s_userHeap, ptr, size);
}
__attribute__((section(".ramtext"))) void userInitHeap(void *base, size_t size) { heapInit(&s_userHeap, base, size); }

__attribute__((section(".ramtext"))) void *kern_malloc(size_t size) {
    struct HeapRegisters unused;
    return heapMalloc(&s_kernHeap, size, &unused);
}
__attribute__((section(".ramtext"))) void kern_free(void *ptr) { heapFree(ptr); }
__attribute__((section(".ramtext"))) void *kern_realloc(void *ptr, size_t size) {
    return heapRealloc(&s_kernHeap, ptr, size);
}
__attribute__((section(".ramtext"))) void kern_initheap(void *base, size_t size) { heapInit(&s_kernHeap, base, size); }
