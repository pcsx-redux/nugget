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

#include <EASTL/algorithm.h>
#include <stdint.h>

#include "psyqo/fragment-concept.hh"
#include "psyqo/fragments.hh"
#include "psyqo/kernel.hh"
#include "psyqo/shared.hh"

namespace psyqo {

class GPU;

class OrderingTableBase {
  public:
    static void clear(psyqo::Fragments::ChainEntry* table, size_t size);
};

/**
 * @brief The ordering table. Used to sort fragments before sending them to the GPU.
 *
 * @details This class is used to sort fragments before sending them to the GPU.
 * The GPU will then process the fragments in the order specified by the ordering
 * table. Since the PS1 GPU doesn't have any depth buffer, the ordering table is
 * used to roughly sort the fragments by their Z value. Each fragment is assigned
 * a "bucket" based on its Z value. The fragments inside a bucket are NOT sorted.
 * The bucket with the highest Z value is drawn first, and within a bucket the
 * fragment which was inserted last is drawn first.
 * The `GPU` class `chain` function can be used to schedule an ordering table
 * to be sent to the GPU.
 *
 * @tparam N The number of buckets in the ordering table. The larger the number,
 * the more precise the sorting will be, but the more memory will be used: 4
 * bytes per bucket, and 4 more.
 * @tparam safety Whether `insert` clamps the Z values. With `Safe::No`, a value
 * outside of the range writes outside of the table.
 */
template <size_t N = 4096, Safe safety = Safe::Yes>
class OrderingTable : public OrderingTableBase {
  public:
    OrderingTable() { clear(); }

    /**
     * @brief Clears the ordering table.
     *
     * @details This function clears the ordering table. The table is automatically
     * cleared by the `GPU` class after it has been sent to the GPU, so this function
     * is only useful if you want to clear the ordering table without sending it to
     * the GPU, which should be a rare use case.
     */
    void clear() { OrderingTableBase::clear(m_table, N); }

    /**
     * @brief Inserts a fragment into the ordering table.
     *
     * @details This function inserts a fragment into the ordering table. The fragment
     * will be inserted into the bucket corresponding to its Z value. Any value outside
     * of the range [0, N - 1] will be clamped to the nearest valid value when `safety`
     * is set to `Safe::Yes`, which is the default.
     *
     * Keep fragments short: the GPU DMA sends a whole fragment without waiting for
     * the GPU, so a fragment over 17 words that starts while the GPU is still drawing
     * gets corrupted on hardware, which PCSX-Redux does not reproduce. Insert one
     * primitive per fragment rather than packing several into one. See
     * tests/gpu/dma-node.
     *
     * @param frag The fragment to insert.
     * @param z The Z value of the fragment.
     */
    template <Fragment Frag>
    void insert(Frag& frag, int32_t z) {
        // Ordering tables sort individual polygons, so a packet large enough to need the oversized
        // encoding is nonsense here and deliberately unsupported. Catch it at the definition site
        // instead: past the chain entry, sizeof(Frag) covers the payload (plus count, on the fixed
        // variants), so it is a conservative upper bound, and it costs nothing at runtime.
        static_assert((sizeof(Frag) - sizeof(Fragments::ChainEntry)) / sizeof(uint32_t) <= 255,
                      "Fragment too big to be inserted into an ordering table");
        auto* table = m_table + 1;
        if constexpr (safety == Safe::Yes) {
            z = eastl::clamp(z, int32_t(0), int32_t(N - 1));
        }
#ifdef PS1_PC_PORT
        frag.set(table[z].next, frag.getActualFragmentSize());
        table[z].set(&frag, 0);
#else
        frag.set(&table[z], frag.getActualFragmentSize());
        table[z].head = reinterpret_cast<uint32_t>(&frag) & 0xffffff;
#endif
    }

    // NOTE: can't use from other classes (PCGPU) otherwise
    psyqo::Fragments::ChainEntry m_table[N + 1];

  private:
    friend class GPU;
};
/**
 * @brief An ordering table whose bucket count is chosen at runtime.
 *
 * @details Behaves like `OrderingTable`, for when the number of buckets is only
 * known at runtime, for example when it comes from loaded data. It does not own
 * its storage: the caller provides `buckets + 1` entries, which must outlive the
 * table and every frame the GPU reads it in. Schedule it with `GPU::chain`.
 *
 * @tparam safety Whether to check the storage, and to clamp the Z values.
 */
template <Safe safety = Safe::Yes>
class DynamicOrderingTable : public OrderingTableBase {
  public:
    /**
     * @brief Sets the table up on the given storage, and clears it.
     *
     * @param storage At least `buckets + 1` entries.
     * @param buckets The number of buckets.
     */
    DynamicOrderingTable(psyqo::Fragments::ChainEntry* storage, size_t buckets) : m_table(storage), m_size(buckets) {
        if constexpr (safety == Safe::Yes) {
            psyqo::Kernel::assert(storage && buckets > 0,
                                  "DynamicOrderingTable: needs storage and at least one bucket");
        }
        clear();
    }

    /**
     * @brief Clears the ordering table, as `OrderingTable::clear`.
     */
    void clear() { OrderingTableBase::clear(m_table, m_size); }

    /**
     * @brief Inserts a fragment into the ordering table, as `OrderingTable::insert`.
     *
     * @param frag The fragment to insert.
     * @param z The Z value of the fragment.
     */
    template <Fragment Frag>
    void insert(Frag& frag, int32_t z) {
        static_assert((sizeof(Frag) - sizeof(Fragments::ChainEntry)) / sizeof(uint32_t) <= 255,
                      "Fragment too big to be inserted into an ordering table");
        auto* table = m_table + 1;
        if constexpr (safety == Safe::Yes) {
            z = eastl::clamp(z, int32_t(0), int32_t(m_size - 1));
        }
#ifdef PS1_PC_PORT
        frag.set(table[z].next, frag.getActualFragmentSize());
        table[z].set(&frag, 0);
#else
        frag.set(&table[z], frag.getActualFragmentSize());
        table[z].head = reinterpret_cast<uint32_t>(&frag) & 0xffffff;
#endif
    }

    /**
     * @brief The number of buckets.
     */
    size_t size() const { return m_size; }

    // NOTE: can't use from other classes (PCGPU) otherwise
    psyqo::Fragments::ChainEntry* m_table;

  private:
    size_t m_size;
    friend class GPU;
};

}  // namespace psyqo
