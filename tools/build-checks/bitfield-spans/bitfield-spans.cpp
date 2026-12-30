#include <stdint.h>

#include "common/util/bitfield.hh"

using Utilities::BitField;
using Utilities::BitSpan;

// Two flags of the same shape, told apart by their own types.
struct Visible : BitSpan<bool> {};
struct Solid : BitSpan<bool> {};
typedef BitSpan<uint32_t, 6> Count;
typedef BitSpan<int32_t, 6> Delta;
typedef BitField<Visible, Count, Solid, Delta> Good;

static_assert(sizeof(Good) == 2);
static_assert(Utilities::BitFieldInternal::ComputeOffset<Visible, Visible, Count, Solid, Delta>::offset() == 0);
static_assert(Utilities::BitFieldInternal::ComputeOffset<Solid, Visible, Count, Solid, Delta>::offset() == 7);

bool move(Good& field) {
    field.set<Solid>(field.get<Visible>());
    field.set<Delta>(-1);
    return field.get<Solid>();
}

// The same padding twice is fine, as long as nothing accesses it.
typedef BitSpan<uint8_t, 4> Red;
typedef BitSpan<int8_t, 4> Green;
typedef BitSpan<uint32_t, 4> Padding;
typedef BitField<Red, Padding, Green, Padding> Padded;

static_assert(sizeof(Padded) == 2);
static_assert(Utilities::BitFieldInternal::ComputeOffset<Green, Red, Padding, Green, Padding>::offset() == 8);

void copy(Padded& field) {
    field.clear();
    field.set<Green>(field.get<Red>());
}

#if DUPLICATE == 1
bool duplicate(BitField<BitSpan<bool>, BitSpan<bool, 1>>& field) { return field.get<BitSpan<bool>>(); }
#elif DUPLICATE == 2
void duplicate(BitField<BitSpan<bool>, BitSpan<bool, 1>>& field) { field.set<BitSpan<bool>>(true); }
#elif DUPLICATE == 3
// Not next to each other, and not the first one.
unsigned duplicate(Padded& field) { return field.get<Padding>(); }
#endif
