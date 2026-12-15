/*

MIT License

Copyright (c) 2024 PCSX-Redux authors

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

#include <EASTL/utility.h>
#include <stdint.h>

#include "psyqo/fragments.hh"
#include "psyqo/kernel.hh"
#include "psyqo/primitive-concept.hh"
#include "psyqo/shared.hh"

namespace psyqo {

namespace internal {

template <typename Policy, Safe safety = Safe::Yes>
class BaseBumpAllocator {
  public:
    BaseBumpAllocator(const BaseBumpAllocator&) = delete;
    BaseBumpAllocator& operator=(const BaseBumpAllocator&) = delete;
    BaseBumpAllocator(BaseBumpAllocator&&) = delete;
    BaseBumpAllocator& operator=(BaseBumpAllocator&&) = delete;
    template <typename... Args>
        // This crashes on gcc-16.2, so we disable the requires clause for now.
        // It's intended to have a clearer compile-time error in case the Policy
        // cannot be constructed with the given arguments, but I guess we can't
        // have nice things.
        // requires requires(Args&&... args) { Policy(eastl::forward<Args>(args)...); }
    BaseBumpAllocator(Args&&... args) noexcept
        : m_policy(eastl::forward<Args>(args)...), m_current(m_policy.memory()) {}

    template <Primitive P, typename... Args>
    Fragments::SimpleFragment<P>& allocateFragment(Args&&... args) {
        static constexpr size_t size = sizeof(Fragments::SimpleFragment<P>);
        if constexpr (safety == Safe::Yes) {
            psyqo::Kernel::assert(remaining() >= size, "BaseBumpAllocator: Out of memory");
        }
        uint8_t* ptr = m_current;
        m_current += size;
        return *new (ptr) Fragments::SimpleFragment<P>(eastl::forward<Args>(args)...);
    }
    template <typename T, typename... Args>
    T& allocate(Args&&... args) {
        // Rounding to 4 keeps the cursor 4-aligned, so fragments allocated
        // afterwards stay aligned.
        size_t size = (sizeof(T) + 3) & ~size_t(3);
        uint8_t* ptr = m_current;
        if constexpr (alignof(T) > 1) {
            static constexpr size_t a = alignof(T) - 1;
            auto alignedptr = reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(ptr) + a) & ~a);
            size += alignedptr - ptr;
            ptr = alignedptr;
        }
        if constexpr (safety == Safe::Yes) {
            psyqo::Kernel::assert(remaining() >= size, "BaseBumpAllocator: Out of memory");
        }
        m_current += size;
        return *new (ptr) T(eastl::forward<Args>(args)...);
    }
    void reset() { this->m_current = m_policy.memory(); }
    size_t remaining() const { return m_policy.capacity() - (this->m_current - m_policy.memory()); }
    size_t used() const { return this->m_current - m_policy.memory(); }
    size_t capacity() const { return m_policy.capacity(); }

  private:
    Policy m_policy;
    uint8_t* m_current;
};

template <size_t N, Safe safety = Safe::Yes>
class BumpAllocator {
  public:
    BumpAllocator() noexcept {}
    uint8_t* memory() { return m_memory; }
    const uint8_t* memory() const { return m_memory; }
    size_t capacity() const { return N; }

  private:
    uint8_t m_memory[N] __attribute__((aligned(4)));
};

template <Safe safety = Safe::Yes>
class DynamicBumpAllocator {
  public:
    DynamicBumpAllocator(void* storage, size_t size) noexcept
        : m_memory(reinterpret_cast<uint8_t*>(storage)), m_size(size) {
        if constexpr (safety == Safe::Yes) {
            psyqo::Kernel::assert(storage && (reinterpret_cast<uintptr_t>(storage) & 3) == 0,
                                  "DynamicBumpAllocator: storage must be non-null and 4-byte aligned");
        }
    }

    uint8_t* memory() { return m_memory; }
    const uint8_t* memory() const { return m_memory; }
    size_t capacity() const { return m_size; }

  private:
    uint8_t* m_memory;
    size_t m_size;
};

}  // namespace internal

/**
 * @brief A bump allocator for fragments.
 *
 * @details This allocator is used to allocate fragments without the need for
 * dynamic memory allocation. It is useful for allocating fragments to render in a
 * complex scene, where the number of fragments isn't known at compile time.
 *
 * The allocator will need to be reset at the beginning of each frame, to ensure
 * that the memory is properly reused. Also, don't forget to double buffer the
 * allocator when chaining fragments allocated with it.
 *
 * The allocate method works with both primitives, and custom fragments. It will
 * always return a reference to the allocated fragment.
 *
 * @tparam N The size of the memory buffer in bytes.
 */
template <size_t N, Safe safety = Safe::Yes>
using BumpAllocator = internal::BaseBumpAllocator<typename internal::BumpAllocator<N, safety>, safety>;

/**
 * @brief A bump allocator whose capacity is chosen at runtime.
 *
 * @details Same interface as `BumpAllocator`, for when the capacity is only known
 * at runtime. It does not own its storage: the caller provides `size` bytes,
 * 4-byte aligned, which must outlive every fragment allocated from it.
 */
template <Safe safety = Safe::Yes>
using DynamicBumpAllocator = internal::BaseBumpAllocator<typename internal::DynamicBumpAllocator<safety>, safety>;

}  // namespace psyqo
