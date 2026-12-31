#include "GearDisplay.h"

namespace GearDisplay
{
    namespace
    {
        using Type = RE::WEAPON_TYPE;
        using Slot = RE::BIPED_OBJECTS;

        // 使用骨架当前的装备节点，保留 IED 改过的父节点、位置、旋转和缩放。
        // 同一种物品双持时，左右必须用不同的槽。只允许原版共用的斧锤与弓弩回退。
        struct Anchor
        {
            const char* name{};
            const char* alternate{};
        };
        Anchor Select(RE::TESForm* form, bool left)
        {
            if (!form) return {};
            if (auto* armor = form->As<RE::TESObjectARMO>(); left && armor && armor->IsShield())
                return { "ShieldBack" };
            auto* weapon = form->As<RE::TESObjectWEAP>();
            if (!weapon) return {};
            switch (weapon->GetWeaponType()) {
            case Type::kOneHandSword: return { left ? "WeaponSwordLeft" : "WeaponSword" };
            case Type::kOneHandAxe: return { left ? "WeaponAxeLeft" : "WeaponAxe" };
            case Type::kOneHandMace: return { left ? "WeaponMaceLeft" : "WeaponMace" };
            case Type::kOneHandDagger: return { left ? "WeaponDaggerLeft" : "WeaponDagger" };
            case Type::kStaff: return { left ? "WeaponStaffLeft" : "WeaponStaff" };
            case Type::kTwoHandSword: return { left ? "WeaponBackLeft" : "WeaponBack" };
            // 双节点同时存在时，主手战斧和战锤的原件仍在 WeaponBack，弩在 WeaponBow。
            // 副手双手斧则先找 SDS 使用的专用左侧节点。
            case Type::kTwoHandAxe: return { left ? "WeaponBackAxeMaceLeft" : "WeaponBack",
                                            left ? "WeaponBackLeft" : "WeaponBackAxeMace" };
            case Type::kBow: return { "WeaponBow" };
            case Type::kCrossbow: return { "WeaponBow", "WeaponCrossbow" };
            default: return {};
            }
        }

        bool Under(Object* object, Object* ancestor)
        {
            for (unsigned i = 0; object && i < 48; ++i, object = object->parent)
                if (object == ancestor) return true;
            return false;
        }

        // 只接到当前人物骨架的躯干或腿部。排除手中的同名模型、零缩放和错挂的自定义槽。
        bool Usable(Object* target, Object& root)
        {
            if (!target || !target->AsNode() || !Under(target, &root)) return false;
            for (auto* p = target; p && p != &root; p = p->parent) {
                if (p->GetAppCulled() || !(p->local.scale > .001f)) return false;
                const std::string_view n = p->name.c_str() ? p->name.c_str() : "";
                if (n == "WEAPON" || n == "SHIELD" || n == "NPC L Forearm [LLar]" ||
                    n == "NPC R Forearm [RLar]") return false;
                if (n == "NPC Pelvis [Pelv]" || n == "NPC Spine2 [Spn2]" ||
                    n == "NPC Spine1 [Spn1]" || n == "NPC Spine [Spn0]") return true;
            }
            return false;
        }

        // 不把武器碰撞体带到背上。绝不沿共享的子对象改写原件。
        bool DisplayOnly(Object* copy, unsigned depth)
        {
            if (depth > 48) return false;
            copy->collisionObject.reset();
            if (auto* branch = copy->AsNode()) {
                for (const auto& child : branch->GetChildren()) {
                    if (child && (child->parent != branch || !DisplayOnly(child.get(), depth + 1)))
                        return false;
                }
            }
            return true;
        }

        // Biped 记录和实际手骨同时匹配。弓在右手装备栏，却可能实际拿在左手。
        template <class Match>
        const RE::BIPOBJECT* Find(RE::PlayerCharacter& player, Object& grip, Match accept)
        {
            const auto& body = player.GetBiped(false);
            if (!body) return nullptr;
            auto* left = player.GetEquippedObject(true);
            auto* right = player.GetEquippedObject(false);
            for (unsigned index = Slot::kShield; index < Slot::kQuiver; ++index) {
                if (index > Slot::kShield && index < Slot::kHandToHandMelee) continue;
                const auto& slot = body->objects[index];
                if (slot.item && (slot.item == left || slot.item == right) && slot.partClone &&
                    accept(slot) && Under(slot.partClone.get(), &grip)) return &slot;
            }
            return nullptr;
        }
    }

    Item Locate(RE::PlayerCharacter& player, Object& root, Object& grip, bool left)
    {
        const auto* part = Find(player, grip, [](const auto& slot) { return !slot.partClone->GetAppCulled(); });
        if (!part) return {};
        const auto names = Select(part->item, left);
        if (!names.name) return {};
        for (auto* name : { names.name, names.alternate }) {
            if (!name) continue;
            auto* node = root.GetObjectByName(RE::BSFixedString(name));
            if (Usable(node, root)) return { part->item, part->partClone.get(), node->AsNode() };
        }
        return { part->item, part->partClone.get(), nullptr };
    }

    void Copy::Clear()
    {
        if (visual && visual->parent) visual->parent->DetachChild(visual.get());
        // 归还本次确实隐藏过的部件。挂在手骨上的其他装备、技能道具和本来就
        // 不显示的部件均不触碰，避免误显示武器的其他形态。
        for (const auto& child : covered) {
            if (child->parent == original.get() && child->GetAppCulled()) child->SetAppCulled(false);
        }
        covered.clear();
        // 收刀时 SDS 可能把同一件模型移到新父节点。仍只归还本次取得的具体原件。
        if (original && original->GetAppCulled())
            original->SetAppCulled(false);
        visual.reset();
        original.reset();
        node.reset();
        parent.reset();
        id = 0;
    }

    bool Copy::Valid(RE::PlayerCharacter& player, Object& root, Object& grip) const
    {
        return (!node || (visual && visual->parent == node.get() && Usable(node.get(), root))) &&
               original && original->parent == parent.get() && Under(&grip, &root) &&
               Find(player, grip, [this](const auto& slot) {
                   return slot.partClone.get() == original.get() && slot.item->GetFormID() == id;
               });
    }

    bool Copy::Maintain(RE::PlayerCharacter& player, Object& root, Object& grip)
    {
        // 连按下一枚咒物时，游戏可能重新显示仍在同一只手上的原件。
        // 仅在本次收纳继续、挂点和持物身份都没变时补回显隐，不重建副本。
        if (!Valid(player, root, grip)) return false;
        if (!original->GetAppCulled()) {
            original->SetAppCulled(true);
            for (const auto& child : covered)
                if (child->parent == original.get() && !child->GetAppCulled()) child->SetAppCulled(true);
        }
        return true;
    }

    bool Copy::Hide(const Item& item)
    {
        if (original || !item.form || !item.model || !item.model->parent ||
            item.model->GetAppCulled()) return false;
        original.reset(item.model);
        parent.reset(item.model->parent);
        id = item.form->GetFormID();
        // 下一枚咒物会在两次技能更新之间解除原件根节点的隐藏。
        // 同时覆盖该模型当前可见的直属分支，防止这段间隙出现两把副手武器。
        // 不移动手骨、不改模型缩放，也不碰原件的碰撞和材质。
        if (auto* root = item.model->AsNode()) {
            for (const auto& child : root->GetChildren()) {
                if (!child || child->parent != root || child->GetAppCulled()) continue;
                covered.push_back(child);
                child->SetAppCulled(true);
            }
        }
        item.model->SetAppCulled(true);
        return true;
    }

    bool Copy::Show(const Item& item, const char* label)
    {
        if (visual || original || !item.form || !item.mount || !item.model || !item.model->parent ||
            item.model->GetAppCulled()) return false;
        RE::NiPointer<RE::NiObject> object{ item.model->Clone() };
        if (!object || object.get() == item.model) return false;
        auto* copy = static_cast<Object*>(object.get());
        if (copy->parent || !DisplayOnly(copy, 0)) return false;
        // SDS 等按原件名字查找武器，不应把这份临时显示识别成待拔出的原件。
        copy->name = RE::BSFixedString(label);
        copy->SetAppCulled(false);
        item.mount->AttachChild(copy, true);
        if (copy->parent != item.mount) return false;
        // 刚挂接的副本尚未更新世界坐标。在隐藏原件之前只刷新这一份，
        // 避免先在世界原点停留一帧，不驱动整个人物或武器碰撞。
        RE::NiUpdateData update{};
        update.flags.set(RE::NiUpdateData::Flag::kDirty);
        update.flags.set(RE::NiUpdateData::Flag::kDisableCollision);
        copy->Update(update);
        visual.reset(copy);
        node.reset(item.mount);
        if (Hide(item)) return true;
        Clear();
        return false;
    }
}
