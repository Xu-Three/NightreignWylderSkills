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

        struct Hand
        {
            const bool left;
            Track track{};
            GearDisplay::Ref grip{};
            GearDisplay::Copy display{};

            void Release(const char* why)
            {
                if (display.Model() && Settings::castTiming)
                    logger::info("[收纳] {} 撤下 {:08X} {} {:.3f}s", left ? "左" : "右", display.Id(), why, track.elapsed);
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
                const auto action = track.Step(dt, distance);
                if (action == Track::detach) return Release("结束");
                if (action == Track::keep) {
                    if (display.Model() && !display.Valid(player, root, *grip))
                        Release("换装或挂点变化");
                    return;
                }
                // 本段只做一次查找与克隆。非实体装备和缺失挂点直接沿用动作的隐藏轨。
                const auto start = Clock::now();
                const auto item = GearDisplay::Locate(player, root, *grip, left);
                const bool ok = display.Show(item, left ? "NWS_Stow_L" : "NWS_Stow_R");
                if (Settings::castTiming) {
                    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count();
                    logger::info("[收纳] {} {} {:08X} 挂点={} 距离={:.1f} 用时={}us",
                        left ? "左" : "右", ok ? "挂上" : "沿用隐藏", item.form ? item.form->GetFormID() : 0,
                        item.mount ? item.mount->name.c_str() : "-", std::sqrt(distance), us);
                }
                if (!ok) Release("无显示");
            }
        };
        Hand off{ true }, mainHand{ false };
        GearDisplay::Ref skeleton;
    }

    void Begin(bool both)
    {
        // 两招无缝衔接且左手尚未回手时，延续原件的所有权，不重复挂接。
        off.track.Arm();
        if (both) mainHand.track.Arm();
        else mainHand.Release("钩爪接管");
    }

    void Reset()
    {
        off.Release("清理");
        mainHand.Release("清理");
        skeleton.reset();
    }

    void Tick()
    {
        if (off.track.phase == Track::idle && mainHand.track.phase == Track::idle) {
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
        off.Update(*player, *root, dt);
        mainHand.Update(*player, *root, dt);
    }
}
