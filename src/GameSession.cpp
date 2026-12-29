#include "GameSession.h"
#include "FrameDriver.h"
#include "CastSwitch.h"
#include "SkillEntry.h"
#include "HookAim.h"
#include "HookPull.h"
#include "HookPuppet.h"
#include "HookSkin.h"
#include "PileAudio.h"
#include "PileFire.h"
#include "PileLight.h"

namespace GameSession
{
    namespace
    {
        // 只由读档消息与主线程任务读写。
        bool active = false;

        struct MainMenuSink final : RE::BSTEventSink<RE::MenuOpenCloseEvent>
        {
            RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* event,
                RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
            {
                if (event && event->opening && event->menuName == RE::MainMenu::MENU_NAME) {
                    // 界面事件可能出现在加载过程。只在主线程确认已经退回主菜单后处理。
                    SKSE::GetTaskInterface()->AddTask([] {
                        auto* ui = RE::UI::GetSingleton();
                        if (active && ui && ui->IsMenuOpen(RE::MainMenu::MENU_NAME) &&
                            !ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME)) {
                            Reset();
                            logger::info("[兼容] 主菜单已清理场景引用");
                            if (auto log = spdlog::default_logger()) log->flush();
                        }
                    });
                }
                return RE::BSEventNotifyControl::kContinue;
            }
        } sink;
    }

    void Listen()
    {
        if (auto* ui = RE::UI::GetSingleton()) ui->AddEventSink<RE::MenuOpenCloseEvent>(&sink);
    }

    void Begin()
    {
        active = true;
        FrameRoute::Begin();
    }

    void Reset()
    {
        FrameRoute::Stop();
        if (active) FrameRoute::Report("退出场景");
        active = false;
        CastSwitch::Reset();
        SkillEntry::Reset();
        PileAudio::Reset(false);
        HookAim::Reset();
        HookPull::Reset();
        HookPuppet::Reset();
        HookSkin::Reset();
        PileLight::Reset();
        PileFire::Reset();
    }

    bool Quitting()
    {
        // 直接退出桌面时未必重新进入主菜单。停止本帧的写入和新特效。
        auto* app = RE::Main::GetSingleton();
        if (!app || !app->GetRuntimeData().quitGame) return false;
        if (active) {
            Reset();
            logger::info("[兼容] 退出前已清理场景引用");
            if (auto log = spdlog::default_logger()) log->flush();
        }
        return true;
    }
}
