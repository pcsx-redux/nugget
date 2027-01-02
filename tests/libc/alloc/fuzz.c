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

// The allocator under test is part of this file, so that the checks can read
// its data. The guest test and the host one in tools/build-checks/alloc both
// build this.

#include "fuzz.h"

#include "common/libc/alloc.c"

#define SLOTS 1500
#define MAX_HOLES (SLOTS + 1000)

static struct slot {
    uint8_t *ptr;
    size_t size;
    uint8_t seed;
} s_slots[SLOTS];
// The empty blocks before a call.
static block *s_holes[MAX_HOLES];
static size_t s_holeSizes[MAX_HOLES];
static unsigned s_holeCount;
static uint32_t s_random;

static uint32_t next_random(void) {
    s_random ^= s_random << 13;
    s_random ^= s_random >> 17;
    s_random ^= s_random << 5;
    return s_random;
}

static size_t random_size(void) {
    uint32_t kind = next_random() % 64;
    if (kind < 48) return next_random() % 65;
    if (kind < 62) return next_random() % 600;
    return next_random() % 16384;
}

static uint8_t pattern(const struct slot *slot, size_t i) { return slot->seed + i * 7 + (i >> 8); }

static void fill(struct slot *slot, size_t from) {
    for (size_t i = from; i < slot->size; i++) slot->ptr[i] = pattern(slot, i);
}

static int holds(const struct slot *slot, size_t size) {
    for (size_t i = 0; i < size; i++) {
        if (slot->ptr[i] != pattern(slot, i)) return 0;
    }
    return 1;
}

unsigned alloc_holes(void) {
    unsigned count = 0;
    for (block *b = head; b && (b != &marker); b = b->next) count++;
    return count;
}

static const char *save_holes(void) {
    s_holeCount = 0;
    for (block *b = head; b != &marker; b = b->next) {
        if (s_holeCount == MAX_HOLES) return "the list of empty blocks does not end";
        s_holes[s_holeCount] = b;
        s_holeSizes[s_holeCount++] = b->size;
    }
    return NULL;
}

// The size of the smallest empty block that is big enough, or 0.
static size_t best_fit_size(size_t size) {
    size_t best = 0;
    for (unsigned i = 0; i < s_holeCount; i++) {
        if ((s_holeSizes[i] >= size) && (!best || (s_holeSizes[i] < best))) best = s_holeSizes[i];
    }
    return best;
}

static size_t hole_size_at(const block *b) {
    for (unsigned i = 0; i < s_holeCount; i++) {
        if (s_holes[i] == b) return s_holeSizes[i];
    }
    return 0;
}

// Everything that has to be true of the heap between two calls.
static const char *check_heap(unsigned allocated) {
    block *empty = head;
    block *before = NULL;
    unsigned empties = 0, binned = 0;
    int rover_found = rover == NULL;
    for (block *b = bottom; b != top; before = b, b = at(b, b->size)) {
        if ((b->size < MIN_SIZE) || (b->size & ALIGN_MASK)) return "a block has a bad size";
        if (b->size > (size_t)((char *)top - (char *)b)) return "a block goes past the top";
        if ((uintptr_t)b->next & ALLOCATED) {
            if ((uintptr_t)b->next != ((uintptr_t)before | ALLOCATED)) return "an allocated block has a wrong link";
            allocated--;
        } else {
            if (b != empty) return "the list skips an empty block, or is not in address order";
            if (before && !is_allocated(before)) return "two empty blocks are next to each other";
            if (((empty_block *)b)->before != before) return "an empty block has a wrong link";
            if (b == rover) rover_found = 1;
            empty = b->next;
            empties++;
        }
    }
    if (empty != &marker) return "the list does not end where it should";
    if (allocated) return "the heap has the wrong number of allocated blocks";
    if (!rover_found) return "the rover is not an empty block";
    for (unsigned i = 0; i < BINS; i++) {
        empty_block **link = &bins[i];
        for (empty_block *b = *link; b; link = &b->bin_next, b = *link) {
            if (++binned > empties) return "too many blocks in the bins";
            if (is_allocated(&b->header)) return "an allocated block is in a bin";
            size_t exact = MIN_SIZE + i * (ALIGN_MASK + 1);
            if ((i == LAST_BIN) ? (b->header.size < exact) : (b->header.size != exact))
                return "a block is in the wrong bin";
            if (b->bin_link != link) return "a bin has a wrong link";
        }
    }
    if (binned != empties) return "an empty block is in no bin";
    return NULL;
}

// 1 if the heap has a block nobody allocated from just below this place on.
static unsigned alloc_gap_above(const uint8_t *place) {
    for (block *b = bottom; b != top; b = at(b, b->size)) {
        if ((uint8_t *)b >= place) return 0;
        if (is_allocated(b) && ((uint8_t *)b + b->size > place)) return 1;
    }
    return 0;
}

static const char *check_slots(void) {
    for (unsigned i = 0; i < SLOTS; i++) {
        struct slot *slot = &s_slots[i];
        if (!slot->ptr) continue;
        if (((block *)slot->ptr - 1)->size < slot->size + sizeof(block)) return "a block is too small";
        if (!holds(slot, slot->size)) return "an allocation lost its contents";
    }
    return NULL;
}

static int past_heap_end(const uint8_t *ptr) {
    const block *b = (const block *)ptr - 1;
    return (const char *)b + b->size > (const char *)maximum_heap_end;
}

static const char *do_malloc(struct slot *slot, size_t size) {
    const char *error = save_holes();
    if (error) return error;
    size_t best = best_fit_size(block_size(size));
    uint8_t *ptr = libc_malloc(size);
    if (!ptr) return best ? "malloc failed with an empty block that fits" : NULL;
    if ((uintptr_t)ptr & ALIGN_MASK) return "malloc returned a pointer that is not aligned";
    if (hole_size_at((block *)ptr - 1) != best) return "malloc did not take the best fit";
    if (past_heap_end(ptr)) return "malloc returned a block past libc_heap_end";
    slot->ptr = ptr;
    slot->size = size;
    slot->seed = next_random();
    fill(slot, 0);
    return NULL;
}

static const char *do_free(struct slot *slot) {
    if (!holds(slot, slot->size)) return "free of an allocation that lost its contents";
    libc_free(slot->ptr);
    slot->ptr = NULL;
    return NULL;
}

static const char *do_realloc(struct slot *slot, size_t size) {
    const char *error = save_holes();
    if (error) return error;
    if (size == 0) size = 1;
    size_t old_size = slot->size;
    size_t needed = block_size(size);
    block *b = (block *)slot->ptr - 1;
    size_t room = b->size + hole_size_at(at(b, b->size));
    uint8_t *ptr = libc_realloc(slot->ptr, size);
    if (!ptr) {
        if ((room >= needed) || best_fit_size(needed)) return "realloc failed with room for the new size";
        return holds(slot, old_size) ? NULL : "a failed realloc changed the contents";
    }
    if ((uintptr_t)ptr & ALIGN_MASK) return "realloc returned a pointer that is not aligned";
    if (past_heap_end(ptr)) return "realloc returned a block past libc_heap_end";
    if ((ptr != slot->ptr) && (size <= old_size)) return "realloc moved a block to shrink it";
    if ((ptr != slot->ptr) && (room >= needed)) return "realloc moved a block that had room to grow";
    slot->ptr = ptr;
    slot->size = size;
    if (!holds(slot, size < old_size ? size : old_size)) return "realloc lost the contents";
    fill(slot, old_size);
    return NULL;
}

const char *alloc_add_regions(uint32_t seed, uint8_t *memory, size_t size) {
    const char *error = NULL;
    s_random = seed * 2654435761u + 1;
    libc_free(libc_malloc(0));
    if (libc_heap_add((uint8_t *)top - 64, 64)) return "a region in the heap was added";
    if (libc_heap_add(NULL, 0)) return "a region of no size was added";
    if (libc_heap_add(memory + size - MIN_SIZE + 1, MIN_SIZE - 1)) return "a region too small for a block was added";
    unsigned others = 0;
    for (block *b = bottom; b != top; b = at(b, b->size)) others += is_allocated(b);
    for (size_t i = 0; i < size; i++) memory[i] = (uint8_t)(i * 5);
    uint8_t *end = memory + size;
    // Enough for a block, both ends aligned, and the header of what is above.
    const size_t smallest = 2 * MIN_SIZE + 2 * ALIGN_MASK;
    while (!error && (end - memory > 2000)) {
        // The block at the bottom of the heap is allocated or empty.
        void *held = next_random() % 2 ? libc_malloc(next_random() % 200) : NULL;
        uint8_t *region_end = end - (next_random() % 3 ? next_random() % 300 : 0);
        uint8_t *region = region_end - smallest - next_random() % 1500;
        if (!libc_heap_add(region, region_end - region)) return "a region was refused";
        for (uint8_t *p = region_end; !error && (p < end); p++) {
            if (*p != (uint8_t)((p - memory) * 5)) error = "what is above a region changed";
        }
        others += alloc_gap_above(region_end);
        if (!error) error = check_heap(others + (held != NULL));
        if (((uint8_t *)bottom < region) || ((uint8_t *)bottom > region + ALIGN_MASK))
            error = "the heap starts elsewhere";
        libc_free(held);
        if (!error) error = check_heap(others);
        end = region;
    }
    return error;
}

const char *alloc_fuzz(uint32_t seed, unsigned steps) {
    const char *error = NULL;
    s_random = seed * 2654435761u + 1;
    // The first allocation makes the heap.
    void *first = libc_malloc(0);
    for (size_t size = 1; size <= 64; size++) {
        if (libc_malloc(-size) || libc_realloc(first, -size)) return "a size that wraps gave a block";
    }
    libc_free(first);
    unsigned live = 0, others = 0;
    for (block *b = bottom; b != top; b = at(b, b->size)) others += is_allocated(b);
    unsigned holes = alloc_holes();

    for (unsigned step = 0; !error && (step < steps); step++) {
        // Three parts in four the heap grows, then it shrinks.
        int growing = (step / 1024) % 4 != 3;
        struct slot *slot = &s_slots[next_random() % SLOTS];
        unsigned op = next_random() % 8;
        if (!slot->ptr) {
            if (growing || (op == 0)) error = do_malloc(slot, random_size());
            live += slot->ptr != NULL;
        } else if (op < 2) {
            error = do_realloc(slot, random_size());
        } else if (!growing || (op < 4)) {
            error = do_free(slot);
            live--;
        }
        if (!error && ((step % 16) == 0)) error = check_heap(live + others);
        if (!error && ((step % 256) == 0)) error = check_slots();
    }

    if (error) return error;
    for (unsigned i = 0; !error && (i < SLOTS); i++) {
        if (s_slots[i].ptr) error = do_free(&s_slots[i]);
    }
    if (!error) error = check_heap(others);
    if (!error && (alloc_holes() != holes)) error = "the heap is in pieces after everything was freed";
    return error;
}
