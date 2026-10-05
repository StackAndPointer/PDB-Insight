#include <cstdint>
#include <vector>

struct RenderObjectType { int value; };
struct GameObject { int value; };
struct Plant { int value; };

enum Sexy__Graphics___unnamed_tag_ : int
{
    DRAWMODE_NORMAL = 0x0,
    DRAWMODE_ADDITIVE = 0x1
};

struct __declspec(dllexport) RenderItem
{
    RenderObjectType mRenderObjectType;
    int mZPos;
    GameObject *mGameObject;
    Plant *mPlant;
};

struct __declspec(dllexport) TemplateHolder
{
    const std::vector<RenderItem> items;
};

class __declspec(dllexport) CallingConventionContract
{
public:
    void __thiscall update(RenderItem *item);
};

enum class __declspec(dllexport) Mode2D : std::uint8_t
{
    Mode0 = 0,
    Mode2D = 2
};

struct __declspec(dllexport) NestedAnonymousContract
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


