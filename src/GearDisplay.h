#pragma once
#include <vector>

// 第三人称临时显示。调用者在已确认的游戏线程按实际动作决定哪只手需要收纳。
// 不保存角色指针，不发装备事件。每个实例只拥有自己的替身和自己设过的显隐。
namespace GearDisplay
{
    using Object = RE::NiAVObject;
    using Ref = RE::NiPointer<Object>;

    struct Item
    {
        RE::TESForm* form{};
        Object* model{};
        RE::NiNode* mount{};
    };

    Item Locate(RE::PlayerCharacter& player, Object& root, Object& grip, bool left);

    class Copy
    {
    public:
        void Clear();
        bool Show(const Item& item, const char* label);
        bool Hide(const Item& item);
        bool Held() const { return original.get() != nullptr; }
        bool Valid(RE::PlayerCharacter& player, Object& root, Object& grip) const;
        bool Maintain(RE::PlayerCharacter& player, Object& root, Object& grip);
        Object* Model() const { return visual.get(); }
        RE::FormID Id() const { return id; }

    private:
        Ref original, parent, visual, node;
        std::vector<Ref> covered;
        RE::FormID id{};
    };
}
