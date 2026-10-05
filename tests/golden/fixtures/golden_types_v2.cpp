// Second golden PDB fixture used to exercise ABI diff reporting.
//
// It intentionally diverges from golden_types.cpp in a deterministic set of
// ways so the harness can assert added types, member size changes, bitfield
// layout changes, added vtable slots, and a moved base-class offset.

enum GoldenEnum : unsigned short
{
    GoldenEnum_Zero = 0,
    GoldenEnum_One = 1,
    GoldenEnum_Max = 0xffff
};

struct GoldenBaseA
{
    int baseA;
};

struct GoldenBaseB
{
    int baseB;
};

// GoldenBaseA stays 4 bytes in the baseline. In v2 the derived record pads the
// first base to 8 bytes, which moves GoldenBaseB from offset 4 to offset 8.
// That base-offset move is a breaking ABI change the diff must report.
struct alignas(8) GoldenBaseAPadded : GoldenBaseA
{
    int padding;
};

struct GoldenDerived : GoldenBaseAPadded, GoldenBaseB
{
    long long derived;
};

struct GoldenAnonymous
{
    union
    {
        int asInt;
        float asFloat;
    };
    struct
    {
        int nestedX;
        int nestedY;
    };
};

struct GoldenFlattenedUnionTail
{
    int leading;
    int second;
    union
    {
        void *asGameObject;
        void *asSource;
        void *asTarget;
        void *asValue;
        int asGridY;
        long long asScore;
    };
};

struct GoldenLeadingThenFlattenedUnion
{
    int leading;
    int second;
    union
    {
        int asInt;
        float asFloat;
    };
};

struct GoldenBitfield
{
    unsigned int low : 3;
    unsigned int high : 5;
    unsigned int rest : 24;
    unsigned int extra : 1;
};

struct GoldenNested
{
    struct Inner
    {
        int value;
    };
    Inner inner;
    Inner *pointer;
};

// Complex declarators must participate in ABI diffing. v2 widens the array and
// changes the function-pointer parameter list so type/size changes are visible
// without relying on an offset move.
struct GoldenComplexDeclarations
{
    int values[8];
    const unsigned char *bytes;
    void (*callback)(int, double *);
};

template <typename T>
struct GoldenTemplate
{
    T value;
    T *pointer;
};

struct GoldenUsesTemplate
{
    GoldenTemplate<int> concrete;
    GoldenTemplate<float> *pointer;
};

struct GoldenVirtualBase
{
    virtual ~GoldenVirtualBase() = default;
    virtual int value() const { return 7; }
};

struct GoldenWithVTable : GoldenVirtualBase
{
    // payload is intentionally absent in v2 so the diff reports member-removed.
    virtual int extraSlot() const { return 9; }
};

// Divergent type: the only ABI-visible addition in this fixture.
struct GoldenAdded
{
    int added;
};

extern "C" __declspec(dllexport) int GoldenFixtureAnchorV2(
    GoldenDerived *d, GoldenAnonymous *a, GoldenFlattenedUnionTail *ft,
    GoldenLeadingThenFlattenedUnion *lfu, GoldenBitfield *b,
    GoldenNested *n, GoldenComplexDeclarations *cd, GoldenWithVTable *v,
    GoldenUsesTemplate *t,
    GoldenTemplate<int> *ti, GoldenTemplate<float> *tf, GoldenEnum *e,
    GoldenAdded *added)
{
    return d->derived + a->asInt + ft->leading + ft->second +
           lfu->leading + lfu->second + lfu->asInt +
           static_cast<int>(b->low) + n->inner.value +
           cd->values[0] + (cd->bytes != nullptr ? 1 : 0) +
           static_cast<int>(t->concrete.value) + ti->value +
           static_cast<int>(tf->value) + static_cast<int>(*e) + added->added;
}
