#include "SkillEntry.h"
#include "Settings.h"

namespace SkillEntry
{
    namespace
    {
        using Player = RE::PlayerCharacter;
        using Effect = RE::EffectSetting;
        using Clock = std::chrono::steady_clock;
        constexpr char variable[] = "iNWS_Entry";
        constexpr unsigned war = 1, bottle = 2, jump = 4, sprint = 8;
        RE::TESIdleForm* special{};
        Effect *ash{}, *dew{}, *talent{}, *claw{}, *stake{};
        std::atomic<unsigned> active{}, applied{};
        bool restore{};
        Clock::time_point end{};

        // 只检查环战技自己的记录。B107 不要求 FC4 仍在，空中还要看 FA6。
        unsigned Shared(RE::MagicTarget* target)
        {
            if (!target) return 0;
            return (ash && target->HasMagicEffect(ash) ? war : 0u) |
                   (dew && target->HasMagicEffect(dew) ? bottle : 0u) |
                   (talent && target->HasMagicEffect(talent) ? jump : 0u);
        }

        bool Playing(RE::MagicTarget* target, Effect* marker)
        {
            using Flag = RE::ActiveEffect::Flag;
            auto* list = target ? target->GetActiveEffectList() : nullptr;
            if (!marker || !list) return false;
            for (auto* e : *list) {
                if (e && !e->flags.any(Flag::kInactive) && !e->flags.any(Flag::kDispelled) &&
                    e->GetBaseObject() == marker) return true;
            }
            return false;
        }

        // 这里只记录玩家的占位变化。读取生效列表和写图变量都留给主线程。
        using Event = RE::TESMagicEffectApplyEvent;
        using Result = RE::BSEventNotifyControl;
        struct Observer final : RE::BSTEventSink<Event>
        {
            Result ProcessEvent(const Event* event, RE::BSTEventSource<Event>*) override
            {
                if (!event || !event->magicEffect) return Result::kContinue;
                const auto id = event->magicEffect;
                const auto bit = ash && id == ash->GetFormID() ? war : dew && id == dew->GetFormID() ? bottle :
                                 talent && id == talent->GetFormID() ? jump : 0u;
                if (bit && event->target.get() == Player::GetSingleton()) applied.fetch_or(bit);
                return Result::kContinue;
            }
        } observer;

        void Disarm(Player* player)
        {
            if (player) player->SetGraphVariableInt(RE::BSFixedString(variable), 0);
            end = {};
        }
    }

    bool Register(RE::BSScript::IVirtualMachine* vm)
    {
        if (!vm) return false;
        vm->RegisterFunction("EntryHint", "NWSPileNative", Hint, true);
        vm->RegisterFunction("TryAlternate", "NWSPileNative", TryAlternate, false);
        return true;
    }

    void Install()
    {
        auto* data = RE::TESDataHandler::GetSingleton();
        auto* source = RE::ScriptEventSourceHolder::GetSingleton();
        if (special || !source) return;
        if (!data || !GetModuleHandleA("BFCO.dll") || !GetModuleHandleA("AnimationInjector.dll") ||
            !GetModuleHandleA("OpenAnimationReplacer.dll")) return;
        auto* bfco = data->LookupModByName("SCSI-ACTbfco-Main.esp");
        if (!bfco || bfco->GetCompileIndex() == 0xFF) return;
        auto* idle = data->LookupForm<RE::TESIdleForm>(0x94E, "SCSI-ACTbfco-Main.esp");
        if (!idle || idle->animEventName != std::string_view("attackPowerStartDualWield")) return;
        constexpr auto rim = "EldenSkyrim_RimSkills.esp";
        ash = data->LookupForm<Effect>(0xB107, rim);
        talent = data->LookupForm<Effect>(0xFA6, rim);
        dew = data->LookupForm<Effect>(0xB63C, rim);
        claw = data->LookupForm<Effect>(Settings::markerID, Settings::plugin);
        stake = data->LookupForm<Effect>(0x808, Settings::plugin);
        special = idle;
        Reset();
        source->AddEventSink<RE::TESMagicEffectApplyEvent>(&observer);
    }

    void Reset()
    {
        active = applied = 0;
        restore = special != nullptr;
        end = {};
    }

    std::int32_t Hint(RE::StaticFunctionTag*, bool air)
    {
        const auto bits = active.load() | applied.load();
        if (bits & war) return !air && (bits & sprint) ? 2 : 1;
        return (bits & (air ? bottle | jump : bottle)) ? 1 : 0;
    }

    bool TryAlternate(RE::StaticFunctionTag*, RE::Actor* actor, bool hook, bool air)
    {
        auto* player = Player::GetSingleton();
        if (!special || !player || actor != player) return false;
        auto* target = player->AsMagicTarget();
        auto* process = player->GetActorRuntimeData().currentProcess;
        const auto bits = Shared(target);
        if (!(bits & (air ? war | bottle | jump : war | bottle)) || !process ||
            !Playing(target, hook ? claw : stake) || !special->CheckConditions(player, nullptr, false)) return false;
        // AI 不在或变量尚未注册时，保留旧入口，绝不能放出一记普通重特殊攻击。
        const RE::BSFixedString name(variable);
        const std::int32_t requested = hook ? 1 : 2;
        std::int32_t value{};
        if (!player->GetGraphVariableInt(name, value) || !player->SetGraphVariableInt(name, requested)) return false;
        restore = false;
        end = Clock::now() + 400ms;
        const bool accepted = process->PlayIdle(player, special, nullptr);
        if (!accepted) Disarm(player);
        if (Settings::hookLog || Settings::pileLog) logger::info(
            "[换招入口] {} 空中={} 占用={} 请求={}", hook ? "钩爪" : "桩柱", air, bits, accepted);
        return accepted;
    }

    void Tick()
    {
        if (!restore && end == Clock::time_point{} && !active.load() && !applied.load()) return;
        auto* player = Player::GetSingleton();
        if (!player || !player->Is3DLoaded()) return;
        const auto additions = applied.exchange(0);
        if (restore || additions || active.load()) {
            auto bits = additions | Shared(player->AsMagicTarget());
            if (bits & war) {
                // 战意不足也会给 B107，但没有冲刺重击要退出，直接用备用入口。
                // SendStops 和脚本询问可能跨帧。只在这次 B107 有效期内记住已经发生的冲刺。
                auto* process = player->GetActorRuntimeData().currentProcess;
                auto* attack = process && process->high ? process->high->attackData.get() : nullptr;
                if ((active.load() & sprint) ||
                    (attack && attack->event == std::string_view("attackPowerStart_Sprint"))) bits |= sprint;
            }
            active = bits;
        }
        // OAR 激活即清零。读档、请求被取消或未激活都不得把本次许可留给下次输入。
        if (restore) {
            Disarm(player);
            restore = false;
        } else if (end != Clock::time_point{}) {
            std::int32_t value{};
            if (player->GetGraphVariableInt(RE::BSFixedString(variable), value) && !value) {
                end = {};
                if (Settings::hookLog || Settings::pileLog) logger::info("[换招入口] 选片后已归零");
            } else if (Clock::now() >= end) {
                Disarm(player);
                if (Settings::hookLog || Settings::pileLog) logger::info("[换招入口] 超时归零");
            }
        }
    }
}
