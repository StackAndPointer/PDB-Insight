#include "golden_types.cpp"
#include "Layouts.h"
#include <cstring>

// Independent oracle: compile the original definitions in the same TU.
#define SAME_SIZE(T) static_assert(sizeof(T) == sizeof(pdb_layout::T))
#define SAME_OFFSET(T, field) static_assert(offsetof(T, field) == offsetof(pdb_layout::T, field))
SAME_SIZE(GoldenAnonymous);
SAME_OFFSET(GoldenAnonymous, asFloat);
SAME_OFFSET(GoldenAnonymous, nestedY);
SAME_SIZE(GoldenAnonymousStructWithUnion);
SAME_OFFSET(GoldenAnonymousStructWithUnion, tail);
SAME_OFFSET(GoldenAnonymousStructWithUnion, trailing);
SAME_SIZE(GoldenNestedAnonymous);
SAME_OFFSET(GoldenNestedAnonymous, nestedInt);
SAME_OFFSET(GoldenNestedAnonymous, nestedTail);
SAME_SIZE(GoldenOverlay);
SAME_OFFSET(GoldenOverlay, whole);
SAME_OFFSET(GoldenOverlay, low);
SAME_OFFSET(GoldenOverlay, high);
SAME_SIZE(GoldenOverlayRecord);
SAME_OFFSET(GoldenOverlayRecord, wide);
SAME_OFFSET(GoldenOverlayRecord, first);
SAME_OFFSET(GoldenOverlayRecord, second);
SAME_OFFSET(GoldenOverlayRecord, tail);
SAME_SIZE(GoldenOnlyUnion);
SAME_OFFSET(GoldenOnlyUnion, integer);
SAME_OFFSET(GoldenOnlyUnion, real);
SAME_SIZE(GoldenPacked);
SAME_OFFSET(GoldenPacked, point);
SAME_OFFSET(GoldenPacked, point.y);
SAME_OFFSET(GoldenPacked, data.value);
SAME_OFFSET(GoldenPacked, grid[1][2]);
SAME_SIZE(GoldenBitOverlay);
SAME_OFFSET(GoldenBitOverlay, tail);
SAME_SIZE(GoldenSmall);
static_assert(unsigned(pdb_layout::GoldenSmall::High) == unsigned(GoldenSmall::High));
SAME_SIZE(GoldenDerived);
SAME_SIZE(GoldenPaddedDerived);
SAME_SIZE(GoldenNested);
SAME_SIZE(GoldenComplexDeclarations);
SAME_OFFSET(GoldenComplexDeclarations, bytes);
SAME_OFFSET(GoldenComplexDeclarations, callback);
SAME_SIZE(GoldenBitfield);
SAME_SIZE(GoldenEnum);

int main() {
    GoldenBitfield original{};
    pdb_layout::GoldenBitfield generated{};
    original.low = generated.low = 5;
    original.high = generated.high = 17;
    original.rest = generated.rest = 0xa5f1;
    if (std::memcmp(&generated, &original, sizeof(original))) return 1;
    GoldenBitOverlay bits{};
    pdb_layout::GoldenBitOverlay copy{};
    bits.flag = copy.flag = 1;
    bits.code = copy.code = 23;
    return std::memcmp(&copy, &bits, sizeof(bits)) != 0;
}
