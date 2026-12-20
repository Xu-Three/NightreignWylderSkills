#include "AirInterface.h"
#include "Settings.h"

namespace AirInterface
{
    namespace
    {
        void* Player() { return RE::PlayerCharacter::GetSingleton(); }

        // 仅供转向模块在 SKSE 游戏任务中取样。沿用 5.0.2 的第三人称、拔刀和受击限制。
        bool View(void* expected, NWSAirView* out)
        {
            auto* actor = RE::PlayerCharacter::GetSingleton();
            auto* camera = RE::PlayerCamera::GetSingleton();
            auto* ui = RE::UI::GetSingleton();
            if (!out || !actor || actor != expected || !ui || ui->GameIsPaused() ||
                !camera || !camera->currentState || !camera->IsInThirdPerson() || !camera->cameraRoot) return false;
            const auto* state = actor->AsActorState();
            if (!state || state->IsSwimming() || state->IsStaggered() ||
                state->GetLifeState() != RE::ACTOR_LIFE_STATE::kAlive ||
                state->GetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal ||
                state->GetKnockState() != RE::KNOCK_STATE_ENUM::kNormal ||
                state->GetWeaponState() != RE::WEAPON_STATE::kDrawn) return false;
            const auto& rotation = camera->cameraRoot->world.rotate;
            *out = { rotation.entry[0][1], rotation.entry[1][1], actor->GetAngleZ(), 0.f, 0.f };
            if (auto* controls = RE::PlayerControls::GetSingleton()) {
                const auto& move = controls->data.moveInputVec;
                out->moveX = move.x;
                out->moveY = move.y;
            }
            return true;
        }

        struct Listener final : RE::BSTEventSink<RE::TESMagicEffectApplyEvent>
        {
            RE::FormID effect{};
            void (*begin)(void*){};

            RE::BSEventNotifyControl ProcessEvent(const RE::TESMagicEffectApplyEvent* event,
                RE::BSTEventSource<RE::TESMagicEffectApplyEvent>*) override
            {
                if (event && event->magicEffect == effect && event->target && event->target.get() == Player())
                    begin(event->target.get());
                return RE::BSEventNotifyControl::kContinue;
            }
        };
        Listener listener;
    }

    void Install()
    {
        if (!REL::Module::IsAE() || listener.begin || !GetModuleHandleA("NWSAirSteer.dll")) return;
        auto* data = RE::TESDataHandler::GetSingleton();
        auto* holder = RE::ScriptEventSourceHolder::GetSingleton();
        auto* art = data ? data->LookupForm<RE::EffectSetting>(0x80B, Settings::plugin) : nullptr;
        NWSAirInterface api{ 1, sizeof(NWSAirInterface), Player, View, nullptr };
        if (!art || !holder || !SKSE::GetMessagingInterface()->Dispatch(NWS_AIR_MESSAGE, &api, sizeof(api), "NWSAirSteer") ||
            !api.begin) {
            logger::warn("[转向] 空中转向未启用或接口不可用，保留原动作");
            return;
        }
        listener.effect = art->GetFormID();
        listener.begin = api.begin;
        holder->AddEventSink<RE::TESMagicEffectApplyEvent>(&listener);
        logger::info("[转向] 已连接独立转向模块，空中机械效果 {:08X}", listener.effect);
    }
}
