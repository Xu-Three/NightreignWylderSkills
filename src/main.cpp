// 追踪者技艺 SKSE 插件入口。加载时检查依赖，读档前清理跨帧状态。
#include "Carry.h"
#include "GameSession.h"
#include "RuntimeLayout.h"
#include "FrameDriver.h"
#include "HookAim.h"
#include "HookContact.h"
#include "HookFacing.h"
#include "HookPuppet.h"
#include "HookSkin.h"
#include "PileLight.h"
#include "PileAudio.h"
#include "PileFire.h"
#include "PileImpact.h"
#include "CastTiming.h"
#include "AirInterface.h"
#include "CastSwitch.h"
#include "SkillEntry.h"
#include "HookPull.h"
#include "Settings.h"

namespace
{
    constexpr auto kVersion = "6.6.0";   // 与 version.txt / xmake.lua 同步

    // 4.9.1：前置框架自检。缺任何一个都会让钩爪 / 桩柱的某段链路静默失效，以前只能靠人工比对日志。
    //   只记日志，不改变行为（TDM 另由 HookFacing / HookAim 取接口时记录）。
    void CheckDependencies()
    {
        struct Dep
        {
            const char* dll;
            const char* use;
        };
        static constexpr Dep kDeps[] = {
            { "OpenAnimationReplacer.dll", "OAR：把冲刺重击换成自拉 / 空中 / 拉人 / 打桩动作" },
            { "BFCO.dll", "BFCO：冲刺重击状态、连招派生窗口" },
            { "PayloadInterpreter.dll", "Payload Interpreter：机械特效、派生窗口、扣点冷却注释" },
            { "AnimationInjector.dll", "Animation Injector：钩爪跳" },
            { "TrueDirectionalMovement.dll", "TDM：锁朝向、锁定目标" },
            { "Precision.dll", "Precision：钩爪 / 打桩命中判定" },
        };
        int missing = 0;
        for (const auto& d : kDeps) {
            if (GetModuleHandleA(d.dll)) {
                logger::info("[前置] {} 已加载（{}）", d.dll, d.use);
            } else {
                ++missing;
                logger::warn("[前置] {} 未加载 —— {} 将不工作", d.dll, d.use);
            }
        }
        logger::info("[前置] 自检完成：缺失 {} 个", missing);
    }

    void SetupLog()
    {
        auto folder = SKSE::log::log_directory();
        if (!folder) {
            return;
        }
        auto path = *folder / "NightreignWylderSkills.log";
        auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path.string(), true);
        auto log = std::make_shared<spdlog::logger>("log", std::move(sink));
        spdlog::set_default_logger(std::move(log));
        spdlog::set_level(spdlog::level::info);
        spdlog::flush_on(spdlog::level::warn);
    }

    bool installed = false;

    void OnMessage(SKSE::MessagingInterface::Message* a_msg)
    {
        if (!installed) return;
        switch (a_msg->type) {
        case SKSE::MessagingInterface::kPostLoad:
            HookFacing::OnPostLoad();
            break;
        case SKSE::MessagingInterface::kPostPostLoad:
            HookPull::PublishGround();
            break;
        case SKSE::MessagingInterface::kDataLoaded:
            FrameRoute::Report("数据就绪");
            CheckDependencies();
            PileImpact::OnDataLoaded();
            AirInterface::Install();
            if (Settings::enabled) {
                Carry::OnDataLoaded();
            }
            CastTiming::Install();
            CastSwitch::Install();
            SkillEntry::Install();
            PileAudio::Install();
            HookContact::Install();
            HookAim::OnDataLoaded();
            GameSession::Listen();
            // 无警告时也保留完整的接口自检。游戏正常退出不一定会析构插件日志器。
            if (auto log = spdlog::default_logger()) log->flush();
            break;
        case SKSE::MessagingInterface::kPreLoadGame:
            FrameRoute::Report("读档前");
            GameSession::Reset();
            break;
        case SKSE::MessagingInterface::kPostLoadGame:
            if (!a_msg->data) {
                GameSession::Reset();
                logger::warn("[兼容] 读档失败，未启动技能更新");
                break;
            }
            [[fallthrough]];
        case SKSE::MessagingInterface::kNewGame:
            FrameRoute::Report("进入游戏");
            PileAudio::Reset(true);
            HookSkin::Reset();
            PileLight::Reset();
            PileFire::Reset();
            if (Settings::enabled) {
                Carry::OnGameLoaded();
            }
            HookPull::Reset();
            HookPuppet::Reset();
            HookAim::OnGameLoaded();
            CastTiming::OnLoad();
            HookFacing::OnGameLoaded();
            GameSession::Begin();
            break;
        default:
            break;
        }
    }
}

extern "C" DLLEXPORT bool SKSEPlugin_Load(const SKSE::LoadInterface* a_skse)
{
    if (!a_skse || a_skse->IsEditor()) return false;
    const auto runtime = a_skse->RuntimeVersion().pack();
    if (RuntimeLayout::Select(runtime) == RuntimeLayout::Build::Unknown) {
        OutputDebugStringW(L"NightreignWylderSkills 未适配此运行时，跳过加载");
        return false;
    }
    SKSE::Init(a_skse, SKSE::InitInfo{ .log = false, .trampoline = true, .trampolineSize = 128 });
    SetupLog();
    logger::info("追踪者技艺 SKSE 插件 {} 加载", kVersion);
    if (GetModuleHandleA("NightreignHookJumpInertia.dll")) {
        logger::warn("旧版独立补丁 NightreignHookJumpInertia.dll 仍在加载：钩爪跳惯性会被处理两次，请在 MO2 中禁用“追踪者钩爪跳惯性补丁”");
    }
    Settings::Load();
    if (!RuntimeLayout::Prepare(runtime)) {
        logger::error("[兼容] 运行时校验失败，未注册回调或修改游戏调用点");
        return false;
    }
    auto* messages = SKSE::GetMessagingInterface();
    auto* papyrus = SKSE::GetPapyrusInterface();
    if (!messages || !papyrus || !SKSE::GetTaskInterface() || SKSE::GetTrampoline().free_size() < 4 * 14) {
        logger::error("[兼容] SKSE 接口或跳板空间不足，取消安装");
        return false;
    }
    // 注册后不能返回加载失败，否则 SKSE 卸载 DLL 会留下失效的回调。
    if (!messages->RegisterListener(OnMessage)) return false;
    if (!papyrus->Register(CastTiming::Register) || !papyrus->Register(SkillEntry::Register)) {
        logger::error("[施放] 桩柱接口注册失败，跳过安装");
        return true;
    }
    // 初爆后的延时铺火独立于钩索、补光和诊断开关。
    if (!HookPuppet::Install()) return true;
    HookPull::Install(runtime);
    installed = true;
    if (auto log = spdlog::default_logger()) log->flush();
    return true;
}
