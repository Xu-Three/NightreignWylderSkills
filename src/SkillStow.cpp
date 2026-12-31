#include "SkillStow.h"
#include "GearDisplay.h"
#include "Settings.h"
#include "StowTrack.h"

namespace SkillStow
{
    namespace
    {
        using Clock = std::chrono::steady_clock;
        using Object = GearDisplay::Object;

        std::atomic<bool> hookClip{};
        bool pile{};
        GearDisplay::Ref paired;

        struct Hand
        {
            const bool left;
            Track track{};
            GearDisplay::Ref grip{};
            GearDisplay::Copy display{};

            void Release(const char* why)
            {
                if (display.Held() && Settings::castTiming)
                    logger::info("[收纳] {} {} {:08X} {} {:.3f}s", left ? "左" : "右",
                        display.Model() ? "撤下" : "解除临时隐藏", display.Id(), why, track.elapsed);
                display.Clear();
                grip.reset();
                track = {};
            }

            void Update(RE::PlayerCharacter& player, Object& root, float dt)
            {
                if (track.phase == Track::idle) return;
                if (!grip) grip.reset(root.GetObjectByName(RE::BSFixedString(left ? "SHIELD" : "WEAPON")));
                if (!grip || !grip->parent) return Release("无手骨");
                const auto distance = grip->local.translate.SqrLength();
                // 桩柱两手始终同进同出。双持下 SHIELD 可能不动，此时用 WEAPON 作参照。
                const auto guide = left && paired ? paired->local.translate.SqrLength() : 0.f;
                const auto action = track.Step(dt, (std::max)(distance, guide), left && !pile && hookClip.load());
                if (action == Track::detach) return Release("结束");
                if (action == Track::keep) {
                    if (display.Held() && !display.Maintain(player, root, *grip))
                        Release("换装或挂点变化");
                    return;
                }
                // 本段只做一次查找与克隆。无挂点时只暂时隐藏核实过的装备，不移动或卸下。
                const auto start = Clock::now();
                const auto item = GearDisplay::Locate(player, root, *grip, left);
                const bool ok = display.Show(item, left ? "NWS_Stow_L" : "NWS_Stow_R");
                const bool hidden = !ok && display.Hide(item);
                if (Settings::castTiming) {
                    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count();
                    logger::info("[收纳] {} {} {:08X} 挂点={} 距离={:.1f} 用时={}us",
                        left ? "左" : "右", ok ? "挂上" : hidden ? "临时隐藏" : "无持物", item.form ? item.form->GetFormID() : 0,
                        item.mount ? item.mount->name.c_str() : "-", std::sqrt(distance), us);
                }
                if (!ok && !hidden) Release("无显示");
            }
        };
        Hand off{ true }, mainHand{ false };
        GearDisplay::Ref skeleton;
    }

    void HookClip(bool playing) { hookClip.store(playing); }

    void Begin(bool both)
    {
        // 两招无缝衔接且左手尚未回手时，延续原件的所有权，不重复挂接。
        pile = both;
        if (both) HookClip(false);
        else paired.reset();
        off.track.Arm();
        if (both) mainHand.track.Arm();
        else mainHand.Release("钩爪接管");
    }

    void Reset()
    {
        HookClip(false);
        paired.reset();
        pile = false;
        off.Release("清理");
        mainHand.Release("清理");
        skeleton.reset();
    }

    void Tick()
    {
        if (off.track.phase == Track::idle && mainHand.track.phase == Track::idle) {
            if (paired) paired.reset();
            if (skeleton) skeleton.reset();
            return;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* camera = RE::PlayerCamera::GetSingleton();
        auto* state = player ? player->AsActorState() : nullptr;
        if (!state || !state->IsWeaponDrawn() || !camera || !camera->IsInThirdPerson() ||
            !player->Is3DLoaded() || player->IsDead() || player->IsInRagdollState() ||
            player->IsInKillMove() || player->IsStaggering()) return Reset();
        auto* root = player->Get3D(false);
        if (!root || (skeleton && skeleton.get() != root)) return Reset();
        if (auto* ui = RE::UI::GetSingleton(); ui && ui->GameIsPaused()) return;
        if (!skeleton) skeleton.reset(root);
        const float dt = RE::GetSecondsSinceLastFrame();
        if (!std::isfinite(dt) || dt < 0.f) return Reset();
        if (pile && !paired) paired.reset(root->GetObjectByName(RE::BSFixedString("WEAPON")));
        off.Update(*player, *root, dt);
        mainHand.Update(*player, *root, dt);
    }
}
