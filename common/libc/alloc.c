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

#include "common/libc/alloc.h"

#include <stddef.h>
#include <stdint.h>

#include "common/hardware/pcsxhw.h"
#ifdef ALLOC_DEBUG
#include "common/syscalls/syscalls.h"
#endif

// TL;DR: this is a simple memory allocator that uses a linked list of
// empty blocks to keep track of the free memory. Allocated blocks are
// not in any list, but have a header that contains the size of the block.
// Memory is always aligned to 8 bytes on 32-bit platforms, and 16 bytes on
// 64-bit platforms. The allocator is not thread-safe, and is not
// re-entrant. It is not designed to be used in a multi-threaded environment.
// The heap is not resized. An allocation takes the smallest empty block
// that is big enough. Programs with many small objects, like Lua scripts, can
// have hundreds of empty blocks. So that few calls have to walk the whole
// list, empty blocks are also sorted by size, and every block knows the one
// before it in memory. Last but not least, the memory allocator respects the
// posix malloc/free/realloc interface, in particular:
// 1. Allocating 0 bytes will return a valid pointer, which can be freed.
// 2. Re-allocating a pointer to a smaller size is always guaranteed to
//    succeed and to return the same pointer.
// 3. Re-allocating a pointer to 0 bytes will behave as if free was called.
// 4. Re-allocating a NULL pointer will behave like a call to malloc.

// Align to 8 bytes on 32-bit platforms,
// and 16 bytes on 64-bit platforms.
#define ALIGN_MASK ((2 * sizeof(void *)) - 1)
#define ALIGN_TO(x) (((uintptr_t)(x) + ALIGN_MASK) & ~ALIGN_MASK)

extern char __heap_start;
extern char __stack_start;
// Bytes kept free below __stack_start for the stack. Its value is the symbol
// address. Weak, so a link without it keeps the whole range for the heap.
extern char __stack_reserve __attribute__((weak));

// The header of every block, empty or allocated. The blocks follow each
// other in memory from the bottom to the top of the heap, and two empty
// blocks are never next to each other: they are merged.
typedef struct block_ {
    // In an empty block, the next empty block in address order.
    // In an allocated block, the block right before it in memory, empty or
    // not, plus ALLOCATED. That is NULL for the block at the bottom.
    struct block_ *next;
    // The size of the block, in bytes, including this header. This is 0 only
    // in the end-of-list marker.
    size_t size;
} block;

#define ALLOCATED 1

// What an empty block holds after its header. The memory of an empty block
// belongs to the allocator, so this costs nothing, but no block can be
// smaller than this. When less would remain of an empty block, the
// allocation gets all of it.
typedef struct empty_block_ {
    block header;
    // The next block in the same bin, and the pointer that points to this one.
    struct empty_block_ *bin_next;
    struct empty_block_ **bin_link;
    // The block right before this one in memory. Always an allocated one.
    block *before;
} empty_block;

#define MIN_SIZE ALIGN_TO(sizeof(empty_block))

// Empty blocks are also sorted by size into bins, without order inside a bin.
// All bins but the last hold a single size: MIN_SIZE, then one alignment unit
// more each. The last one holds all the larger blocks.
#define BINS 32
#define LAST_BIN (BINS - 1)

// The header should be exactly as big as the alignment requirement.
// Let's assert that.
_Static_assert(sizeof(block) == (2 * sizeof(void *)), "block is of the wrong size");

// Heap metadata struct, registered with the emulator so
// it can walk the allocator state for the heap viewer, which
// knows the fields up to the marker. All zeroes until the first allocation.
static struct {
    block *head;
    block *bottom;
    block *top;
    void *maximum_heap_end;
    // The marker is here to make sure that the list is always terminated,
    // so when we completely fill the heap, we don't end up with a NULL pointer
    // back to the head. It will never fit any allocation, and will always
    // be the last block in the list.
    block marker;
    // An empty block to start a walk from, or NULL. This is the one found by
    // the last find_previous, which no later change can remove, since each
    // of them starts with a find_previous for the lowest block it touches.
    block *rover;
    empty_block *bins[BINS];
} s_heap_metadata;

// Convenience aliases so the rest of the code reads the same.
#define head s_heap_metadata.head
#define bottom s_heap_metadata.bottom
#define top s_heap_metadata.top
#define maximum_heap_end s_heap_metadata.maximum_heap_end
#define marker s_heap_metadata.marker
#define rover s_heap_metadata.rover
#define bins s_heap_metadata.bins

static inline block *at(void *base, size_t offset) { return (block *)((char *)base + offset); }
static inline int is_allocated(const block *b) { return (uintptr_t)b->next & ALLOCATED; }
static inline block *before_allocated(const block *b) { return (block *)((uintptr_t)b->next & ~(uintptr_t)ALLOCATED); }

static inline size_t bin_index(size_t size) {
    size_t index = (size - MIN_SIZE) / (ALIGN_MASK + 1);
    return index < LAST_BIN ? index : LAST_BIN;
}

// Enable this to debug the allocator very thoroughly. May be used to
// detect memory corruption, and other issues.
#ifdef ALLOC_DEBUG
#define dprintf ramsyscall_printf
static int check_failed(const block *b, const char *reason) {
    ramsyscall_printf("Integrity check failed: block: %p, next: %p, size: %u: %s\n", b, b->next, b->size, reason);
    pcsx_debugbreak();
    return 0;
}

// Goes through all the blocks of the heap, then through all the bins.
static int check_integrity() {
    block *empty = head;
    block *before = NULL;
    unsigned empties = 0, binned = 0;
    for (block *b = bottom; b != top; before = b, b = at(b, b->size)) {
        if (b->size < MIN_SIZE) return check_failed(b, "size is too small");
        if (b->size & ALIGN_MASK) return check_failed(b, "size is not aligned");
        if (b->size > (size_t)((char *)top - (char *)b)) return check_failed(b, "size goes past the top");
        if (is_allocated(b)) {
            if (before_allocated(b) != before) return check_failed(b, "wrong block before");
            continue;
        }
        if (b != empty) return check_failed(b, "empty, but not in the list");
        if (before && !is_allocated(before)) return check_failed(b, "not merged with the block before");
        if (((empty_block *)b)->before != before) return check_failed(b, "wrong block before");
        empty = b->next;
        empties++;
    }
    if (empty != &marker) return check_failed(empty, "in the list, but not an empty block");
    if (rover && is_allocated(rover)) return check_failed(rover, "the rover is not an empty block");
    for (unsigned i = 0; i < BINS; i++) {
        empty_block **link = &bins[i];
        for (empty_block *b = *link; b; link = &b->bin_next, b = *link) {
            if (is_allocated(&b->header)) return check_failed(&b->header, "allocated, but in a bin");
            if (bin_index(b->header.size) != i) return check_failed(&b->header, "in the wrong bin");
            if (b->bin_link != link) return check_failed(&b->header, "wrong bin link");
            if (++binned > empties) return check_failed(&b->header, "too many blocks in the bins");
        }
    }
    if (binned != empties) return check_failed(&marker, "empty blocks missing from the bins");
    ramsyscall_printf("Integrity check passed\n");
    return 1;
}
#else
#define dprintf(...)
#define check_integrity()
#endif

#ifdef USE_PCSXMSAN
void *libc_malloc(size_t size) { return pcsx_msanAlloc(size); }
void libc_free(void *ptr) { pcsx_msanFree(ptr); }
void *libc_realloc(void *ptr, size_t size) { return pcsx_msanRealloc(ptr, size); }
int libc_heap_add(void *start, size_t size) { return 0; }
#else
static void add_to_bin(empty_block *b, size_t size) {
    b->header.size = size;
    empty_block **link = &bins[bin_index(size)];
    empty_block *next = *link;
    b->bin_next = next;
    b->bin_link = link;
    if (next) next->bin_link = &b->bin_next;
    *link = b;
}

static void remove_from_bin(empty_block *b) {
    empty_block *next = b->bin_next;
    *b->bin_link = next;
    if (next) next->bin_link = b->bin_link;
}

// Finds the last empty block before b, or NULL if there is none. The argument
// before is the block right before b in memory. This walks in two ways at
// once, and stops at the first that gets there:
// 1. Back from b through the allocated blocks, to the first empty one. This is
//    short when there are many empty blocks.
// 2. Along the list of empty blocks, which is short when there are few, or
//    when b is close to the block of the previous call.
static block *find_previous(block *b, block *before) {
    block *curr = NULL;
    if ((head != &marker) && (head < b)) {
        curr = (rover && (rover < b)) ? rover : head;
        while (is_allocated(before)) {
            block *next = curr->next;
            if ((next == &marker) || (next >= b)) goto found;
            curr = next;
            before = before_allocated(before);
        }
        curr = before;
    }
found:
    rover = curr;
    return curr;
}

// Makes next the empty block after previous, which is NULL for the head.
static inline void link_after(block *previous, block *next) {
    if (previous) {
        previous->next = next;
    } else {
        head = next;
    }
}

// The block at b, if there is one, comes right after before in memory now.
// It has to be an allocated block.
static inline void set_before(block *b, block *before) {
    if (b != top) b->next = at(before, ALLOCATED);
}

// Takes size bytes from the start of an empty block, or all of it if what
// remains would be too small. Returns how many bytes it took. They become a
// part of the block owner, which starts at the same place, or is the
// allocated block right before.
static size_t take(empty_block *b, size_t size, block *owner) {
    block *previous = find_previous(&b->header, b->before);
    block *next = b->header.next;
    block *before = owner;
    size_t remains = b->header.size - size;
    block *after = at(b, b->header.size);
    remove_from_bin(b);
    if (remains < MIN_SIZE) {
        size += remains;
    } else {
        empty_block *rest = (empty_block *)at(b, size);
        rest->header.next = next;
        rest->before = owner;
        add_to_bin(rest, remains);
        next = before = &rest->header;
    }
    link_after(previous, next);
    set_before(after, before);
    void *end = at(b, size);
    if (end > maximum_heap_end) maximum_heap_end = end;
    return size;
}

// The size of the block for an allocation of this many bytes. When the sum
// would wrap, this is a size that no block can have.
static inline size_t block_size(size_t size) {
    if (size > (size_t)-1 - sizeof(block) - ALIGN_MASK) return ~(size_t)ALIGN_MASK;
    size = ALIGN_TO(size + sizeof(block));
    return size < MIN_SIZE ? MIN_SIZE : size;
}

static void initialize_heap() {
    bottom = (block *)ALIGN_TO((void *)&__heap_start);
    // The heap ends __stack_reserve bytes below the stack pointer's start,
    // so an allocation cannot land on the stack. Its size needs to be
    // aligned to the size of a block header. A reserve that leaves no room
    // gives an empty heap, so every allocation fails.
    size_t heap_end = (size_t)&__stack_start - (size_t)&__stack_reserve;
    size_t heap_floor = (size_t)bottom + sizeof(block);
    size_t size = ((size_t)&__stack_reserve < (size_t)&__stack_start) && (heap_end > heap_floor)
                      ? ALIGN_TO(heap_end - heap_floor)
                      : 0;
    if (size < MIN_SIZE) size = 0;
    top = at(bottom, size);
    head = &marker;
    if (size) {
        empty_block *all = (empty_block *)bottom;
        head = bottom;
        head->next = &marker;
        all->before = NULL;
        add_to_bin(all, size);
    }
    if (pcsx_present()) {
        pcsx_registerHeapMetadata(&s_heap_metadata);
    }
}

void *libc_malloc(size_t size_) {
    // Empty allocations don't really exist here, meaning we will always
    // return a valid pointer. We want to store the size of the allocation
    // before the pointer, in the header.
    size_t size = block_size(size_);
    dprintf("libc_malloc(%u) -> %u\n", size_, size);

    // If head is NULL, it means we need to initialize the heap. This means
    // computing the size of the heap, according to the stack pointer.
    if (head == NULL) initialize_heap();

    // Find the best fit, which means the smallest block that is still big
    // enough. This is any block of the first bin that has one, except that the
    // blocks of the last bin have different sizes, so there we look at all of
    // them, unless one has exactly the right size.
    empty_block *best_fit = NULL;
    empty_block **bin = &bins[bin_index(size)];
    empty_block **last_bin = &bins[LAST_BIN];
    while ((bin != last_bin) && !(best_fit = *bin)) bin++;
    if (bin == last_bin) {
        size_t best_size = (size_t)-1;
        for (empty_block *curr = *last_bin; curr && (best_size != size); curr = curr->bin_next) {
            size_t curr_size = curr->header.size;
            if ((curr_size >= size) && (curr_size < best_size)) {
                best_fit = curr;
                best_size = curr_size;
            }
        }
    }

    // If we didn't find a fitting block, return NULL. This is
    // the case when the heap is full, and we've ran out of memory.
    if (best_fit == NULL) {
        dprintf("libc_malloc(%u) failed\n", size_);
        return NULL;
    }

    block *ptr = &best_fit->header;
    block *before = best_fit->before;
    ptr->size = take(best_fit, size, ptr);
    ptr->next = at(before, ALLOCATED);
    ptr++;

    dprintf("libc_malloc(%u) -> %p\n", size_, ptr);
    check_integrity();
    return ptr;
}

void libc_free(void *ptr_) {
    dprintf("libc_free(%p)\n", ptr_);
    // Freeing NULL is a no-op. If the head is NULL, this means the user is
    // trying to free a block that was never allocated. This is undefined
    // behavior, but we will just ignore it, because it's an easy one.
    if ((ptr_ == NULL) || (head == NULL)) {
        return;
    }

    block *b = (block *)ptr_ - 1;
    block *before = before_allocated(b);
    size_t size = b->size;
    block *after = at(b, size);

    // The empty blocks before and after the one we're freeing.
    block *previous = find_previous(b, before);
    block *next = previous ? previous->next : head;

    // If the next one is adjacent, it becomes a part of this one.
    if (next == after) {
        remove_from_bin((empty_block *)next);
        size += next->size;
        after = at(b, size);
        next = next->next;
    }
    // If the previous one is adjacent, this one becomes a part of it.
    // Otherwise, insert this one into the list.
    if (previous && (previous == before)) {
        remove_from_bin((empty_block *)previous);
        size += previous->size;
        b = previous;
    } else {
        link_after(previous, b);
        ((empty_block *)b)->before = before;
    }
    b->next = next;
    add_to_bin((empty_block *)b, size);
    set_before(after, b);
    check_integrity();
}

void *libc_realloc(void *ptr_, size_t size_) {
    dprintf("libc_realloc(%p, %u)\n", ptr_, size_);
    // If the pointer is NULL, we can just call malloc.
    if (ptr_ == NULL) {
        return libc_malloc(size_);
    }

    // If the size is 0, we can just call free.
    if (size_ == 0) {
        libc_free(ptr_);
        return NULL;
    }

    size_t size = block_size(size_);
    block *b = (block *)ptr_ - 1;
    size_t old_size = b->size;

    // Are we shrinking? Then turn what is after the new size into a block
    // of its own, and free it. If it is too small for that, keep it.
    if (size <= old_size) {
        if ((old_size - size) >= MIN_SIZE) {
            block *rest = at(b, size);
            b->size = size;
            rest->size = old_size - size;
            rest->next = at(b, ALLOCATED);
            libc_free(rest + 1);
        }
        return ptr_;
    }

    // We are growing. If the block after this one is empty, and has enough
    // space for the new size, we can just grow the allocation.
    block *after = at(b, old_size);
    if ((after != top) && !is_allocated(after) && ((old_size + after->size) >= size)) {
        b->size = old_size + take((empty_block *)after, size - old_size, b);
        check_integrity();
        return ptr_;
    }

    // We could also grow into an empty block right before this one, but
    // this requires memmove. So let's just ignore this case.

    void *new_ptr = libc_malloc(size_);
    if (new_ptr == NULL) {
        dprintf("libc_realloc(%p, %u) -> NULL\n", ptr_, size_);
        return NULL;
    }
    __builtin_memcpy(new_ptr, ptr_, old_size - sizeof(block));
    libc_free(ptr_);
    return new_ptr;
}

int libc_heap_add(void *start, size_t size) {
    if (head == NULL) initialize_heap();
    uintptr_t floor = (uintptr_t)bottom;
    uintptr_t begin = ALIGN_TO(start);
    uintptr_t end = ((uintptr_t)start + size) & ~(uintptr_t)ALIGN_MASK;
    if ((size > floor) || (end > floor) || (end < begin + MIN_SIZE)) return 0;
    // What is between the region and the heap becomes a block nobody frees. Its
    // header is the last of the region, or lower if that leaves it too small.
    if (end != floor) end = floor - end < MIN_SIZE - sizeof(block) ? floor - MIN_SIZE : end - sizeof(block);
    if ((end < begin) || (end - begin < MIN_SIZE)) return 0;
    block *region = (block *)begin;
    block *last = region;
    if (end != floor) {
        last = (block *)end;
        last->next = at(region, ALLOCATED);
        last->size = floor - end;
    }
    if (bottom != top) {
        if (is_allocated(bottom)) {
            bottom->next = at(last, ALLOCATED);
        } else {
            ((empty_block *)bottom)->before = last;
        }
    }
    // The region goes in as an allocated block, which is then freed.
    region->next = (block *)ALLOCATED;
    region->size = end - begin;
    bottom = region;
    libc_free(region + 1);
    return 1;
}
#endif

void *__builtin_new(size_t size) { return libc_malloc(size); }
void __builtin_delete(void *ptr) { libc_free(ptr); }
// void * operator new(unsigned int);
void *_Znwj(unsigned int size) { return libc_malloc(size); }
// void * operator new[](unsigned int);
void *_Znaj(unsigned int size) { return libc_malloc(size); }
// void operator delete(void*);
void _ZdlPv(void *ptr) { libc_free(ptr); }
// void operator delete[](void*);
void _ZdaPv(void *ptr) { libc_free(ptr); }
// void operator delete(void*, unsigned int);
void _ZdlPvj(void *ptr, unsigned int size) { libc_free(ptr); }
// void operator delete[](void*, unsigned int);
void _ZdaPvj(void *ptr, unsigned int size) { libc_free(ptr); }

void *libc_heap_start() { return bottom; }
void *libc_heap_end() { return maximum_heap_end; }
