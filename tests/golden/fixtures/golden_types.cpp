// Golden PDB fixture for reconstruction regressions.
//
// This file is intentionally small and built as a DLL so CI can generate a
// deterministic PDB without checking a binary into the repository. Each type
// exercises a specific reconstruction path.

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

struct GoldenDerived : GoldenBaseA, GoldenBaseB
{
    int derived;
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

// Regression from a real PDB:
// two ordinary fields occupy 0x0 and 0x4, then a long flattened union tail
// shares one offset. The overlap must not be rebuilt as a sequential layout.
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
    };
};

// This shape is the exact RenderItem regression: a leading 0x0/0x4 pair is
// ordinary layout data, not a broken all-zero record. Only the repeated-offset
// tail may be restored as a flattened anonymous union.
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

// Test a full record with a shared tail: leading 0x0 and 0x4 fields,
// then a repeated-offset tail. It must not be interpreted as an all-zero
// record just because the first member sits at offset zero.
struct GoldenSharedTail
{
    int mKind;
    int mDepth;
    union
    {
        void *mGameObject;
        void *mSource;
        void *mTarget;
        void *mValue;
        int mIndex;
    };
};

struct GoldenNestedAnonymous
{
    struct
    {
        union
        {
            int nestedInt;
            float nestedFloat;
        };
        int nestedTail;
    };
    int trailing;
};

// Nested anonymous aggregates inside an anonymous struct. The union members
// share offset 0 of the inner aggregate, while the struct still advances its
// own tail. A parser that groups by repeated offsets alone can mistake this for
// one outer union group.
struct GoldenAnonymousStructWithUnion
{
    struct
    {
        union
        {
            int asInt;
            float asFloat;
        };
        int tail;
    };
    int trailing;
};

// A named nested UDT nested two levels deep must keep each level's body
// indentation and must not push the enclosing member list one level deeper
// after the nested block closes.
struct GoldenNestedWithAnonymous
{
    struct Inner
    {
        struct Payload
        {
            int asInt;
        };
        Payload payload;
        int innerTail;
    };
    Inner value;
    int trailing;
};

struct GoldenBitfield
{
    unsigned int low : 3;
    unsigned int high : 5;
    unsigned int rest : 24;
};

union GoldenOverlay
{
    unsigned long long whole;
    struct { unsigned low, high; };
};

struct GoldenOverlayRecord
{
    int prefix;
    union {
        unsigned long long wide;
        struct { unsigned first, second; };
    };
    int tail;
};

struct GoldenOnlyUnion
{
    union { int integer; float real; };
};

#pragma pack(push, 1)
struct GoldenPacked
{
    char prefix;
    struct { short x; short y; } point;
    union { unsigned bits; float value; } data;
    unsigned short grid[2][3];
};
#pragma pack(pop)

struct GoldenBitOverlay
{
    union {
        unsigned raw;
        struct { unsigned flag : 1; unsigned : 2; unsigned code : 5; };
    };
    int tail;
};

enum class GoldenSmall : unsigned char { Zero = 0, High = 254 };

extern "C" __declspec(dllexport) unsigned GoldenOverlayAnchor(
    GoldenOverlay *a, GoldenOverlayRecord *b, GoldenOnlyUnion *c,
    GoldenPacked *d, GoldenBitOverlay *e, GoldenSmall *f)
{
    return a->high + b->second + c->integer + d->point.y + e->code + unsigned(*f);
}

struct GoldenNested
{
    struct Inner
    {
        int value;
    };
    Inner inner;
    Inner *pointer;
};

// Complex declarators used by the cross-language exports. Rust and C# cannot
// consume C++ declaration text directly, so these fields must be mapped from
// the structured TypeRef.
struct GoldenComplexDeclarations
{
    int values[4];
    const unsigned char *bytes;
    void (*callback)(int, float *);
};

template <typename T>
struct GoldenTemplate
{
    T value;
    T *pointer;
};

// Instantiates a template while also holding a member whose type identity is
// only reachable through a pointer. DIA keeps the pointer spelling readable but
// the target UDT is external, so the header must stay partial (readable
// instantiation) rather than silently becoming exact. The intentionally
// incomplete forward declaration exercises the cache round-trip gate: after a
// parse-cache load, the unresolved target identity must still be preserved.
struct GoldenOpaqueExternal;

struct GoldenTemplateWithExternal
{
    GoldenTemplate<int> concrete;
    struct GoldenOpaqueExternal* opaque;
};

struct GoldenExternalBase
{
    int baseValue;
};

struct GoldenInheritsExternal : GoldenExternalBase
{
    int payload;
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
    int payload;
};

// Multiple inheritance where the second base cannot start immediately after
// the first: GoldenBaseA is 4 bytes, but GoldenPaddedBase is 8-byte aligned, so
// the second base lands on a padded, non-contiguous offset. This is the offset
// shape that a naive "sum of base sizes" reconstruction gets wrong.
struct alignas(8) GoldenPaddedBase
{
    double wide;
};

struct GoldenPaddedDerived : GoldenBaseA, GoldenPaddedBase
{
    int tail;
};

// Virtual inheritance keeps one shared GoldenBaseA subobject reachable from two
// paths. The direct base stays at offset 0 and the virtual base is recorded
// separately, so the layout must not double-count it.
struct GoldenVirtualDiamondLeft : virtual GoldenBaseA
{
    int left;
};

struct GoldenVirtualDiamondRight : virtual GoldenBaseA
{
    int right;
};

struct GoldenVirtualDiamond : GoldenVirtualDiamondLeft, GoldenVirtualDiamondRight
{
    int bottom;
};

extern "C" __declspec(dllexport) int GoldenFixtureAnchor(GoldenDerived *d,
                                                         GoldenAnonymous *a,
                                                         GoldenFlattenedUnionTail *ft,
                                                         GoldenLeadingThenFlattenedUnion *lfu,
                                                         GoldenSharedTail *ril,
                                                         GoldenNestedAnonymous *na,
                                                         GoldenNestedWithAnonymous *nwa,
                                                         GoldenAnonymousStructWithUnion *asu,
                                                         GoldenBitfield *b,
                                                         GoldenNested *n,
                                                         GoldenComplexDeclarations *cd,
                                                         GoldenWithVTable *v,
                                                         GoldenUsesTemplate *t,
                                                         GoldenTemplateWithExternal *te,
                                                         GoldenInheritsExternal *ie,
                                                         GoldenTemplate<int> *ti,
                                                         GoldenTemplate<float> *tf,
                                                         GoldenEnum *e,
                                                         GoldenPaddedDerived *pd,
                                                         GoldenVirtualDiamond *vd)
{
    return d->derived + a->asInt + ft->leading + ft->second +
           lfu->leading + lfu->second + lfu->asInt +
           ril->mKind + ril->mDepth + (ril->mSource ? 1 : 0) +
           na->trailing + nwa->value.payload.asInt + asu->trailing + asu->asInt +
           static_cast<int>(b->low) + n->inner.value +
           cd->values[0] + (cd->bytes != nullptr ? 1 : 0) +
           v->payload + static_cast<int>(t->concrete.value) +
           static_cast<int>(te->concrete.value) + ti->value +
           ie->payload +
           static_cast<int>(tf->value) + static_cast<int>(*e) +
           pd->tail + vd->bottom;
}
