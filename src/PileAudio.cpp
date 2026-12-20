#include "PileAudio.h"
#include "Settings.h"

namespace PileAudio
{
    namespace
    {
        struct Track
        {
            RE::EffectSetting* effect{};
            RE::BGSSoundDescriptorForm* sound{};
        };
        std::array<Track, 3> tracks{};
        std::atomic<bool> ready{};
        std::atomic<const Track*> pending{};

        // 只在主线程持有本发句柄。效果对象会在驱散时销毁，跨帧仅记所属分支及实例号。
        struct Voice
        {
            const Track* track{};
            std::uint16_t id{};
            RE::BSSoundHandle handle;
        } voice;

        void Stop(bool fade)
        {
            if (!voice.track) return;
            auto& handle = voice.handle;
            if (handle.IsValid() && (!fade || !handle.FadeOutAndRelease(12))) handle.Stop();
            if (Settings::pileLog) logger::info("[桩柱机械] 结束 {:08X} #{}", voice.track->effect->GetFormID(), voice.id);
            voice = {};
        }

        void Play(RE::PlayerCharacter* player, const Track* track, std::uint16_t id)
        {
            Stop(true);
            auto* audio = RE::BSAudioManager::GetSingleton();
            auto* node = player->Get3D();
            if (!node || !audio || !audio->GetSoundHandle(voice.handle, track->sound)) {
                logger::warn("[桩柱机械] 无法建立声源 {:08X}", track->sound->GetFormID());
                return;
            }
            // 沿用游戏描述符的分类、空间衰减和非循环设置，声音跟随角色移动。
            voice.track = track;
            voice.id = id;
            voice.handle.SetPosition(node->world.translate);
            voice.handle.SetObjectToFollow(node);
            if (!voice.handle.Play()) {
                logger::warn("[桩柱机械] 播放失败 {:08X}", track->sound->GetFormID());
                Stop(false);
                return;
            }
            if (Settings::pileLog) logger::info("[桩柱机械] 播放 {:08X} #{} 声音={:08X}",
                track->effect->GetFormID(), id, track->sound->GetFormID());
        }

        struct Sink final : RE::BSTEventSink<RE::TESMagicEffectApplyEvent>
        {
            RE::BSEventNotifyControl ProcessEvent(const RE::TESMagicEffectApplyEvent* e,
                RE::BSTEventSource<RE::TESMagicEffectApplyEvent>*) override
            {
                // 不在施法通知中遍历效果或操作音频。实际装具比按键、选片标记更晚确定。
                if (e && ready.load() && e->target.get() == RE::PlayerCharacter::GetSingleton()) {
                    for (const auto& track : tracks) {
                        if (track.sound && e->magicEffect == track.effect->GetFormID()) {
                            pending.store(&track);
                            break;
                        }
                    }
                }
                return RE::BSEventNotifyControl::kContinue;
            }
        } sink;
    }

    void Install()
    {
        auto* data = RE::TESDataHandler::GetSingleton();
        auto* holder = RE::ScriptEventSourceHolder::GetSingleton();
        if (!data || !holder) return;
        for (RE::FormID i = 0; i < tracks.size(); ++i) {
            auto* effect = data->LookupForm<RE::EffectSetting>(0x809 + i, Settings::plugin);
            auto* sound = data->LookupForm<RE::BGSSoundDescriptorForm>(0x8D0 + i, Settings::plugin);
            // 旧版 ESP 或其他覆盖仍挂原生 Hit 声时，不能再叠上一条。
            if (!effect || !sound || !effect->effectSounds.empty()) {
                logger::warn("[桩柱机械] 装具或声音缺失，或仍挂原音槽，跳过 {:03X}", 0x809 + i);
                continue;
            }
            tracks[i] = { effect, sound };
        }
        holder->AddEventSink<RE::TESMagicEffectApplyEvent>(&sink);
    }

    void Reset(bool inGame)
    {
        ready.store(false);
        pending.store(nullptr);
        Stop(false);
        ready.store(inGame);
    }

    void Tick()
    {
        if (!ready.load()) return;
        const auto* request = pending.exchange(nullptr);
        if (!request && !voice.track) return;
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* ui = RE::UI::GetSingleton();
        if (!player || !ui || ui->IsMenuOpen(RE::MainMenu::MENU_NAME) || player->IsDead() ||
            player->IsStaggering() || player->IsInKillMove()) return Stop(true);

        auto* target = player->AsMagicTarget();
        auto* list = target ? target->GetActiveEffectList() : nullptr;
        if (!list) return Stop(true);
        using Flag = RE::ActiveEffect::Flag;
        bool alive = false;
        RE::ActiveEffect* newest = nullptr;
        for (auto* effect : *list) {
            if (!effect || effect->flags.any(Flag::kDispelled) || effect->flags.any(Flag::kInactive)) continue;
            auto* base = effect->GetBaseObject();
            if (voice.track && base == voice.track->effect && effect->usUniqueID == voice.id) alive = true;
            if (request && base == request->effect && (!newest || effect->elapsedSeconds < newest->elapsedSeconds))
                newest = effect;
        }
        // 只由新通知起播。暂停、自然播完、读回旧效果和同一效果的重复通知都不能重启音轨。
        if (newest && newest->elapsedSeconds <= .30f &&
            (!alive || voice.track != request || voice.id != newest->usUniqueID)) {
            Play(player, request, newest->usUniqueID);
        } else if (!alive) {
            Stop(true);
        }
    }
}
